#pragma once

// 26.x storm. The 26.30 exe only sets when the storm should start (StartSafeZones) and shows the right countdown for an
// existing storm circle; nothing in it creates the circle or moves it to the next phase. So we do that: spawn the
// SafeZoneIndicator, plan every phase from the map's own storm settings, and step through them. The indicator's own
// tick then shrinks the circle, on the server and on every client.

#include "reboot.h"
#include "knownaddresses.h"
#include "hooking.h"
#include "FortGameStateAthena.h"
#include "FortAthenaMapInfo.h"
#include "FortPlayerPawnAthena.h"
#include "DataTableFunctionLibrary.h"
#include "GameplayStatics.h"
#include "GameplayTagContainer.h"
#include "Rotator.h"
#include <vector>
#include <unordered_map>
#include <random>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <format>
#include <string>

namespace Storm26
{
	struct FPhase
	{
		FVector Center;
		float Radius, Wait, Shrink, Damage; // Damage is a fraction of the maximum health, per second.
	};

	inline std::vector<FPhase> Phases;
	inline AActor* Indicator = nullptr;
	inline int32 IndicatorIndex = -1;
	inline int Current = -1;
	inline int FirstPhase = 0; // Where the match starts, not 0 with lategame.
	inline FVector FromCenter;
	inline float FromRadius = 0.f, ShrinkStart = 0.f, ShrinkEnd = 0.f;
	inline bool bFailed = false;
	inline bool bStopped = false; // The match is over: no more phases or damage.

	// The zone buttons and commands. The game's own ones only know its own storm, and the buttons run on another thread, so a
	// press is only noted here and done in Tick.
	enum class ERequest { None, Start, Pause, Shrink, Skip };
	inline std::atomic<ERequest> Request = ERequest::None;
	inline bool bStartNow = false; // Don't wait for the first countdown.
	inline bool bPaused = false;
	inline float PausedAt = 0.f;   // Up to here the pause is already added to the phase's times.

	// 22.40 to 24.40 still run the storm themselves, but on our server its times lie in the past, so it covered the whole map
	// at once and hurt nobody. This keeps their function for it from running (the only one that starts the storm or moves it on),
	// and the storm here takes over.
	inline bool bGamesStormOff = false;

	inline __int64 UpdateSafeZonesPhaseHook(void* GameMode)
	{
		return 0;
	}

	inline void TurnGamesStormOff()
	{
		static void* Original = nullptr;
		auto Addr = KnownAddresses::Get("UpdateSafeZonesPhase");

		if (Addr)
			bGamesStormOff = Hooking::MinHook::Hook((PVOID)Addr, (PVOID)UpdateSafeZonesPhaseHook, &Original, "UpdateSafeZonesPhase");
	}

	// Whether the storm on this build is the one here.
	inline bool IsOurs()
	{
		return bGamesStormOff || RvaOnBuild(26.30, 1) || RvaOnBuild(25.30, 1) || RvaOnBuild(27.11, 1) || RvaOnBuild(28.00, 1) || RvaOnBuild(30.00, 1);
	}

	inline bool Ask(ERequest What)
	{
		if (!IsOurs())
			return false; // Another build: the game's own storm.

		if (What == ERequest::Start && Current == -1)
			bStartNow = true;

		Request = What;
		return true;
	}

	template <typename T>
	inline bool Set(UObject* Object, const char* Name, const T& Value)
	{
		int Offset = Object->GetOffset(Name, false);

		if (Offset == -1)
		{
			LOG_WARN(LogZone, "Storm: {} has no {}.", Object->GetName(), Name);
			return false;
		}

		Object->Get<T>(Offset) = Value;
		return true;
	}

	inline bool IsLive()
	{
		if (!Indicator || Indicator->IsActorBeingDestroyed())
			return false;

		auto Item = GetItemByIndex(IndicatorIndex);
		return Item && Item->Object == Indicator;
	}

	// The map's SafeZoneDefinition gives each phase's size and times as curve rows; the tables below are used for
	// anything it doesn't give.
	// Around: for a late start (lategame26.h), the place all bigger circles are around, and how big the one it starts from may be.
	inline void PlanPhases(AFortGameStateAthena* GameState, const FVector* Around = nullptr, float LargestStart = 0.f)
	{
		Phases.clear();
		FirstPhase = 0;
		static constexpr float Radii[] = { 95000.f, 57500.f, 28750.f, 14375.f, 7200.f, 3600.f, 1650.f, 0.f };
		static constexpr float Waits[] = { 60.f, 90.f, 80.f, 60.f, 45.f, 30.f, 20.f, 15.f };
		static constexpr float Shrinks[] = { 120.f, 90.f, 70.f, 60.f, 60.f, 55.f, 45.f, 60.f };
		static constexpr float Damages[] = { 0.01f, 0.01f, 0.02f, 0.05f, 0.08f, 0.1f, 0.1f, 0.1f };
		constexpr int DefaultCount = 8;

		auto MapInfo = (UObject*)GameState->GetMapInfo();
		int DefinitionOffset = MapInfo ? MapInfo->GetOffset("SafeZoneDefinition", false) : -1;
		int StartRadiusOffset = MapInfo ? MapInfo->GetOffset("SafeZoneStartingRadius", false) : -1;
		constexpr const char* Struct = "/Script/FortniteGame.FortSafeZoneDefinition";
		int CountOffset = FindOffsetStruct(Struct, "Count", false), RadiusOffset = FindOffsetStruct(Struct, "Radius", false);
		int WaitOffset = FindOffsetStruct(Struct, "WaitTime", false), ShrinkOffset = FindOffsetStruct(Struct, "ShrinkTime", false);

		auto Read = [&](int Offset, float Phase, float Default) {
			if (DefinitionOffset == -1 || Offset == -1)
				return Default;

			bool bFound = false;
			float Value = UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)MapInfo + DefinitionOffset + Offset, &bFound, Phase);
			return bFound && std::isfinite(Value) && Value >= 0.f ? Value : Default;
		};

		int Count = DefinitionOffset != -1 && CountOffset != -1 ? (int)UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)MapInfo + DefinitionOffset + CountOffset) : 0;
		bool bFromMap = Count >= 2 && Count <= 20 && Read(RadiusOffset, 0.f, 0.f) > 0.f;

		if (!bFromMap)
			Count = DefaultCount;

		float StartRadius = StartRadiusOffset != -1 ? UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)MapInfo + StartRadiusOffset) : 0.f;
		float FirstRadius = bFromMap ? Read(RadiusOffset, 0.f, Radii[0]) : Radii[0];

		if (!(StartRadius >= FirstRadius))
			StartRadius = (std::max)(FirstRadius, 120000.f);

		std::random_device Device;
		std::mt19937 Rng(Device());
		std::uniform_real_distribution<double> Unit(0.0, 1.0);

		FromCenter = FVector(0, 0, 0); // The middle of the island, as for the bus.
		FromRadius = StartRadius;
		FVector Center = FromCenter;
		float Radius = StartRadius;

		LOG_INFO(LogZone, "Storm: {} phases ({}), starting radius {:.0f}.", Count, bFromMap ? "from the map" : "our own table", StartRadius);

		for (int i = 0; i < Count; ++i)
		{
			int Row = (std::min)(i, DefaultCount - 1);
			FPhase Phase;
			Phase.Radius = bFromMap ? Read(RadiusOffset, (float)i, Radii[Row]) : Radii[Row];
			Phase.Radius = (std::min)(Phase.Radius, Radius);
			Phase.Wait = bFromMap ? Read(WaitOffset, (float)i, Waits[Row]) : Waits[Row];
			Phase.Shrink = bFromMap ? Read(ShrinkOffset, (float)i, Shrinks[Row]) : Shrinks[Row];
			Phase.Damage = Damages[Row];

			// Somewhere inside the circle before it, evenly spread.
			double Distance = std::sqrt(Unit(Rng)) * (Radius - Phase.Radius), Angle = Unit(Rng) * 2.0 * 3.14159265358979;
			Center = FVector(Center.X + std::cos(Angle) * Distance, Center.Y + std::sin(Angle) * Distance, Center.Z);

			if (Around && !FirstPhase)
			{
				Center = *Around;

				if (Phase.Radius <= LargestStart && i + 1 < Count)
					FirstPhase = i + 1;
			}

			Phase.Center = Center;
			Radius = Phase.Radius;
			Phases.push_back(Phase);

			LOG_INFO(LogZone, "Storm: phase {}: radius {:.0f} at {:.0f} {:.0f}, wait {:.0f} s, shrink {:.0f} s.", i, Phase.Radius,
				(double)Center.X, (double)Center.Y, Phase.Wait, Phase.Shrink);
		}
	}

	// The indicator's own list of phases, which it replicates.
	inline void FillPhaseList()
	{
		static auto Struct = FindObject<UStruct>(L"/Script/FortniteGame.FortSafeZonePhaseInfo");
		constexpr const char* Path = "/Script/FortniteGame.FortSafeZonePhaseInfo";
		int ListOffset = Indicator->GetOffset("SafeZonePhases", false);
		int CenterOffset = FindOffsetStruct(Path, "Center", false), RadiusOffset = FindOffsetStruct(Path, "Radius", false);
		int WaitOffset = FindOffsetStruct(Path, "WaitTime", false), ShrinkOffset = FindOffsetStruct(Path, "ShrinkTime", false);
		int DamageOffset = FindOffsetStruct(Path, "DamageInfo", false);
		int Size = Struct ? Struct->GetPropertiesSize() : 0;

		if (ListOffset == -1 || CenterOffset == -1 || RadiusOffset == -1 || WaitOffset == -1 || ShrinkOffset == -1 || DamageOffset == -1 || Size <= 0)
		{
			LOG_WARN(LogZone, "Storm: can't fill the indicator's phase list (list {}, struct size {}).", ListOffset, Size);
			return;
		}

		auto& List = Indicator->Get<TArray<uint8>>(ListOffset);
		auto Data = AllocUnreal<uint8>(Size * Phases.size());

		if (!Data)
			return;

		memset(Data, 0, Size * Phases.size());

		for (size_t i = 0; i < Phases.size(); ++i)
		{
			auto Entry = Data + i * Size;
			*(FVector*)(Entry + CenterOffset) = Phases[i].Center;
			*(float*)(Entry + RadiusOffset) = Phases[i].Radius;
			*(float*)(Entry + WaitOffset) = Phases[i].Wait;
			*(float*)(Entry + ShrinkOffset) = Phases[i].Shrink;
			*(float*)(Entry + DamageOffset) = Phases[i].Damage;
			*(bool*)(Entry + DamageOffset + 4) = true; // bPercentageBasedDamage
		}

		List.Data = Data; // Whatever the class default had is left alone; this happens once.
		List.ArrayNum = List.ArrayMax = (int)Phases.size();
		Set<int>(Indicator, "PhaseCount", (int)Phases.size());
	}

	inline void StartPhase(int Phase, float Time)
	{
		if (Phase > 0)
		{
			FromCenter = Phases[Phase - 1].Center;
			FromRadius = Phases[Phase - 1].Radius;
		}

		Current = Phase;
		auto& Next = Phases[Phase];
		auto& After = Phases[(std::min)((size_t)Phase + 1, Phases.size() - 1)];
		ShrinkStart = Time + Next.Wait;
		ShrinkEnd = ShrinkStart + (std::max)(Next.Shrink, 1.f);

		Set(Indicator, "PreviousCenter", FromCenter);
		Set(Indicator, "PreviousRadius", FromRadius);
		Set(Indicator, "NextCenter", Next.Center);
		Set(Indicator, "NextRadius", Next.Radius);
		Set(Indicator, "NextNextCenter", After.Center);
		Set(Indicator, "NextNextRadius", After.Radius);
		Set(Indicator, "Radius", FromRadius);
		Set(Indicator, "CurrentPhase", Phase);
		Set(Indicator, "HoldingStartTime", Time);
		Set(Indicator, "SafeZoneStartShrinkTime", ShrinkStart);
		Set(Indicator, "SafeZoneFinishShrinkTime", ShrinkEnd);

		if (int Offset = Indicator->GetOffset("CurrentDamageInfo", false); Offset != -1)
		{
			Indicator->Get<float>(Offset) = Next.Damage;
			Indicator->Get<bool>(Offset + 4) = true;
		}

		Indicator->ForceNetUpdate();
		LOG_INFO(LogZone, "Storm: phase {} started at {:.1f}: {:.0f} -> {:.0f}, shrinks {:.1f} to {:.1f}.", Phase, Time, FromRadius, Next.Radius, ShrinkStart, ShrinkEnd);
	}

	inline bool Spawn(AFortGameStateAthena* GameState, UObject* PhaseLogic, float Time)
	{
		int ClassOffset = PhaseLogic->GetOffset("SafeZoneIndicatorClass", false), IndicatorOffset = PhaseLogic->GetOffset("SafeZoneIndicator", false);
		auto Class = ClassOffset != -1 ? PhaseLogic->Get<UClass*>(ClassOffset) : nullptr;

		if (IndicatorOffset == -1)
		{
			LOG_ERROR(LogZone, "Storm: no SafeZoneIndicator on the game phase logic.");
			return false;
		}

		if (!Class)
		{
			static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			Class = LoadObject<UClass>(L"/Game/Athena/SafeZone/SafeZoneIndicator.SafeZoneIndicator_C", BlueprintClass);
		}

		if (!Class)
		{
			LOG_ERROR(LogZone, "Storm: no storm circle class.");
			return false;
		}

		if (Phases.empty())
			PlanPhases(GameState);

		if (FirstPhase > 0)
			FromCenter = Phases[FirstPhase - 1].Center;

		Indicator = GetWorld()->SpawnActor<AActor>(Class, FromCenter, FRotator{ 0, 0, 0 }.Quaternion(), FVector(1, 1, 1),
			CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));

		if (!Indicator)
		{
			LOG_ERROR(LogZone, "Storm: failed to spawn {}.", Class->GetFullName());
			return false;
		}

		IndicatorIndex = Indicator->InternalIndex;
		FillPhaseList();
		StartPhase(FirstPhase, Time);

		// Up to 24.40 the game mode has it and the game state sends its own copy to the players.
		for (UObject* Holder : { PhaseLogic, (UObject*)GameState })
		{
			if (int Offset = Holder->GetOffset("SafeZoneIndicator", false); Offset != -1)
				Holder->Get<AActor*>(Offset) = Indicator;

			if (auto Fn = Holder->FindFunction("OnRep_SafeZoneIndicator"))
				Holder->ProcessEvent(Fn);
		}

		GameState->ForceNetUpdate();
		LOG_INFO(LogZone, "Storm: spawned {}.", Indicator->GetFullName());
		return true;
	}

	// The circle right now, worked out the same way the indicator does it.
	inline void GetCircle(float Time, FVector& Center, float& Radius)
	{
		double Alpha = (std::clamp)((double)(Time - ShrinkStart) / (ShrinkEnd - ShrinkStart), 0.0, 1.0);
		auto& Next = Phases[Current];
		Center = FVector(FromCenter.X + (Next.Center.X - FromCenter.X) * Alpha, FromCenter.Y + (Next.Center.Y - FromCenter.Y) * Alpha, FromCenter.Z);
		Radius = (float)(FromRadius + (Next.Radius - FromRadius) * Alpha);
	}

	// Storm damage, once a second. We found nothing in the exe that applies it, but it may be somewhere we didn't look,
	// so the first pawn outside is watched for a few seconds and we only step in when its health stays the same.
	inline void TickDamage(float Time)
	{
		static float NextTime = 0.f;

		if (Time < NextTime)
			return;

		NextTime = Time + 1.f;

		enum class ESource { Unknown, Game, Us };
		static ESource Source = ESource::Unknown;
		struct FWatch { float Since, Health; };
		static std::unordered_map<AActor*, FWatch> Watched;
		static int Logged = 0;

		if (Source == ESource::Game)
			return;

		if (!RvaOnBuild(26.30, 1))
			Source = ESource::Us; // the game's own damage goes with its own storm

		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawnAthena");
		static auto ForceKillFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.ForceKill");
		auto Pawns = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PawnClass);
		FVector Center;
		float Radius;
		GetCircle(Time, Center, Radius);

		for (int i = 0; i < Pawns.Num(); ++i)
		{
			auto Pawn = (AFortPlayerPawnAthena*)Pawns.at(i);

			if (!Pawn || Pawn->IsActorBeingDestroyed() || !Pawn->GetPlayerState())
				continue;

			static int HealthSetOffset = Pawn->GetOffset("HealthSet", false);

			if (HealthSetOffset != -1 && !Pawn->Get<UObject*>(HealthSetOffset)) // Its health reads as 1 until it's linked.
				continue;

			auto Location = Pawn->GetActorLocation();
			double X = Location.X - Center.X, Y = Location.Y - Center.Y;
			float Health = Pawn->GetHealth();

			if (std::sqrt(X * X + Y * Y) <= Radius || Health <= 0.f)
			{
				Watched.erase(Pawn);
				continue;
			}

			if (Source == ESource::Unknown)
			{
				auto [It, bNew] = Watched.try_emplace(Pawn, FWatch{ Time, Health });

				if (bNew || Time - It->second.Since < 4.f)
					continue;

				Source = Health < It->second.Health ? ESource::Game : ESource::Us;
				LOG_INFO(LogZone, "Storm: {} was outside for {:.0f} s, health {:.0f} -> {:.0f}: {}.", Pawn->GetName(), Time - It->second.Since, It->second.Health, Health,
					Source == ESource::Game ? "the game does the storm damage" : "we do the storm damage");

				if (Source == ESource::Game)
					break;
			}

			float Damage = Phases[Current].Damage * 100.f;

			if (Logged++ < 40)
				LOG_INFO(LogZone, "Storm: {} takes {:.0f} (health {:.0f}).", Pawn->GetName(), Damage, Health);

			if (Health > Damage)
			{
				Pawn->SetHealth(Health - Damage);
			}
			else if (ForceKillFn)
			{
				struct { FGameplayTag DeathReason; AController* KillerController; AActor* KillerActor; } Params{};
				Pawn->ProcessEvent(ForceKillFn, &Params);
			}
		}

		Pawns.Free();
	}

	inline void SendTimes()
	{
		Set(Indicator, "SafeZoneStartShrinkTime", ShrinkStart);
		Set(Indicator, "SafeZoneFinishShrinkTime", ShrinkEnd);
		Indicator->ForceNetUpdate();
	}

	inline void DoRequest(float Time)
	{
		auto What = Request.exchange(ERequest::None);

		if (What == ERequest::None)
			return;

		if (Current == -1)
		{
			LOG_INFO(LogZone, "Storm: button {}, no storm circle yet{}.", (int)What, bStartNow ? ", so it comes right away" : "");
			return;
		}

		if (What == ERequest::Pause || What == ERequest::Start && bPaused)
		{
			bPaused = !bPaused;
			PausedAt = Time;
		}
		else if (What == ERequest::Shrink)
		{
			bPaused = false;

			if (Time < ShrinkStart)
			{
				ShrinkEnd -= ShrinkStart - Time;
				ShrinkStart = Time;
				SendTimes();
			}
		}
		else if (What == ERequest::Skip)
		{
			// Shrunk already, so the next phase starts below.
			ShrinkStart = (std::min)(ShrinkStart, Time - 1.f);
			ShrinkEnd = Time;
			SendTimes();

			if (int Offset = Indicator->GetOffset("Radius", false); Offset != -1)
				Indicator->Get<float>(Offset) = Phases[Current].Radius;

			Indicator->TeleportTo(Phases[Current].Center, FRotator());
		}

		LOG_INFO(LogZone, "Storm: button {} at {:.1f}: phase {}, {}, shrinks {:.1f} to {:.1f}.", (int)What, Time, Current, bPaused ? "paused" : "running", ShrinkStart, ShrinkEnd);
	}

	// A paused phase keeps its place because its times move along with the clock. Four times a second is enough for the screens.
	inline void TickPause(float Time)
	{
		if (!bPaused || Time - PausedAt < 0.25f)
			return;

		ShrinkStart += Time - PausedAt;
		ShrinkEnd += Time - PausedAt;
		PausedAt = Time;
		SendTimes();
	}

	// When the storm begins, as shown to the players. Up to 24.40 it's on the game state.
	inline UObject* GetTimeHolder(AFortGameStateAthena* GameState, UObject* PhaseLogic)
	{
		return PhaseLogic->GetOffset("SafeZonesStartTime", false) != -1 ? PhaseLogic : (UObject*)GameState;
	}

	// Where the game doesn't set that time itself. The wait comes from the map.
	inline bool SetStartTime(AFortGameStateAthena* GameState, UObject* PhaseLogic, float Time)
	{
		auto MapInfo = (UObject*)GameState->GetMapInfo();
		int DelayOffset = MapInfo ? MapInfo->GetOffset("SafeZoneStartDelay", false) : -1;
		float Delay = DelayOffset != -1 ? UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)MapInfo + DelayOffset) : 0.f;

		if (!(Delay >= 1.f && Delay <= 600.f))
			Delay = 60.f;

		LOG_INFO(LogZone, "Storm: starts in {:.0f} s.", Delay);
		return Set(GetTimeHolder(GameState, PhaseLogic), "SafeZonesStartTime", Time + Delay);
	}

	// Called every tick once StartSafeZones has set the start time. PhaseLogic is the object with the SafeZoneIndicator: the game
	// phase logic, or the game mode up to 24.40.
	inline void Tick(AFortGameStateAthena* GameState, UObject* PhaseLogic, float Time)
	{
		if (bFailed || bStopped || !PhaseLogic)
			return;

		if (Current == -1)
			DoRequest(Time);

		if (Current == -1)
		{
			auto TimeHolder = GetTimeHolder(GameState, PhaseLogic);
			int StartOffset = TimeHolder->GetOffset("SafeZonesStartTime", false);
			float StartTime = StartOffset == -1 ? -1.f : TimeHolder->Get<float>(StartOffset);

			if (!bStartNow && (StartTime <= 0.f || Time < StartTime))
				return;

			if (bStartNow)
				Set(TimeHolder, "SafeZonesStartTime", Time);

			bFailed = !Spawn(GameState, PhaseLogic, Time);
			return;
		}

		if (!IsLive())
		{
			LOG_ERROR(LogZone, "Storm: the storm circle is gone; the storm stops here.");
			bFailed = true;
			return;
		}

		TickPause(Time);
		DoRequest(Time);

		// Check that the indicator really shrinks by itself; if not, move it from here.
		static bool bDriveRadius = false, bDriveCenter = false;
		static int CheckedPhase = -1;
		static int RadiusOffset = Indicator->GetOffset("Radius", false);
		FVector Center;
		float Radius;
		GetCircle(Time, Center, Radius);

		if (CheckedPhase != Current && Time >= ShrinkStart + (ShrinkEnd - ShrinkStart) * 0.25f && RadiusOffset != -1)
		{
			CheckedPhase = Current;
			float Actual = Indicator->Get<float>(RadiusOffset);
			auto Location = Indicator->GetActorLocation();

			if (FromRadius - Radius > 50.f && std::abs(Actual - FromRadius) < 1.f)
				bDriveRadius = true;

			// The bots read the circle's centre from the actor's location.
			if (std::hypot(Center.X - FromCenter.X, Center.Y - FromCenter.Y) > 200.0 && std::hypot(Location.X - FromCenter.X, Location.Y - FromCenter.Y) < 1.0)
				bDriveCenter = true;

			LOG_INFO(LogZone, "Storm: phase {} shrinking: radius {:.0f}, expected {:.0f}; at {:.0f} {:.0f}, expected {:.0f} {:.0f}{}{}.", Current, Actual, Radius,
				(double)Location.X, (double)Location.Y, (double)Center.X, (double)Center.Y, bDriveRadius ? "; we shrink it" : "", bDriveCenter ? "; we move it" : "");
		}

		if (bDriveRadius && Time >= ShrinkStart)
			Indicator->Get<float>(RadiusOffset) = Radius;

		if (bDriveCenter && Time >= ShrinkStart)
			Indicator->TeleportTo(Center, FRotator());

		TickDamage(Time);

		if (Time >= ShrinkEnd && Current + 1 < (int)Phases.size())
			StartPhase(Current + 1, Time);
	}
}
