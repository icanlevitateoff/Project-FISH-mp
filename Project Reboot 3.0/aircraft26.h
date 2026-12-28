#pragma once

// 26.x battle bus. The 26.30 server exe has no code that ever moves the game to the Aircraft phase (its
// SpawnAircraft(s) are client-build stubs and nothing calls SetGamePhase(3)), so we do it ourselves:
// spawn the bus, give it a flight path from the map info, hand it to the GamePhaseLogic component, set
// phase 3, put players "in the aircraft", and drop anyone still on board when the drop window ends.

#include "reboot.h"
#include "finder.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "FortPlayerStateAthena.h"
#include "FortPlayerControllerAthena.h"
#include "fishbots.h"
#include "testmode.h"
#include "FortLootPackage.h"
#include "FortPickup.h"
#include "BuildingContainer.h"
#include "GameplayStatics.h"
#include "FortPawn.h"
#include "FortPlayerPawn.h"
#include "FortWeapon.h"
#include "FortWeaponItemDefinition.h"
#include <unordered_set>
#include <map>
#include <set>
#include <random>
#include "Rotator.h"
#include <cmath>
#include "net26.h"
#include "sprint22.h"
#include "abilitytrace26.h"
#include "pickup26.h"
#include "storm26.h"
#include "lategame26.h"
#include <atomic>
#include "victory26.h"
#include "watchdog26.h"
#include "emptyitems26.h"
#include "mapload26.h"
#include "leftovers26.h"
#include "campfire26.h"
#include "vehicleweapon26.h"
#include "navnames26.h"
#include "oldvending27.h"
#include "emotes26.h"
#include "WeakObjectPtr.h"
#include "BuildingSMActor.h"

namespace Aircraft26
{
	inline bool bStarted = false;
	inline std::atomic<bool> bStartAsked = false; // by a button or command, which may run on another thread
	inline bool bForcedDrop = false;
	inline AActor* Bus = nullptr;
	inline float DropStartTime = 0.f, DropEndTime = 0.f, FlightEndTime = 0.f;

	inline bool IsSupported() { return Engine_Version >= 500 && Fortnite_Version >= 25; }

	inline float Now()
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		return GameState ? GameState->GetServerWorldTimeSeconds() : 0.f;
	}

	// UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetGamePhase(this, NewPhase). Authority only; calls
	// HandleGamePhaseChanged and forces a net update.
	inline bool SetGamePhase(UObject* PhaseLogic, EAthenaGamePhase NewPhase)
	{
		static auto Addr = RvaOnBuild(26.30, 0x8D15B1C) | RvaOnBuild(25.30, 0x64DEE00) | KnownAddresses::Get("SetGamePhase");

		if (!Addr || !PhaseLogic)
			return false;

		((void (*)(UObject*, uint8))Addr)(PhaseLogic, (uint8)NewPhase);
		return true;
	}

	// UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetAircrafts(this, const TArray<AFortAthenaAircraft*>&).
	inline bool SetAircrafts(UObject* PhaseLogic, TArray<AActor*>& Aircrafts)
	{
		static auto Addr = RvaOnBuild(26.30, 0x8D15794) | KnownAddresses::Get("SetAircrafts");

		if (Addr && PhaseLogic)
		{
			((void (*)(UObject*, TArray<AActor*>&))Addr)(PhaseLogic, Aircrafts);
			return true;
		}

		static int AircraftsOffset = PhaseLogic ? PhaseLogic->GetOffset("Aircrafts", false) : -1;

		// 25.30 has two lists, the server's and the one that is sent to players, both of weak pointers. With a plain pointer in it
		// "Aircrafts TArray has invalid entries", and nobody was put on the bus (27 December).
		if (AircraftsOffset == -1 && PhaseLogic)
		{
			int Filled = 0;

			for (int i = 0; i < Aircrafts.Num(); ++i)
			{
				auto Aircraft = Aircrafts.at(i);
				auto Item = GetItemByIndex(Aircraft->InternalIndex);

				if (Item && !Item->SerialNumber)
					Item->SerialNumber = 0x3FFFFFF0 + i; // nothing has pointed at it weakly yet, so it has no number; far above the game's own

				FWeakObjectPtr Weak{};
				Weak.ObjectIndex = Aircraft->InternalIndex;
				Weak.ObjectSerialNumber = Item ? Item->SerialNumber : 0;

				for (auto Name : { "Aircrafts_GameState", "Aircrafts_GameMode" })
				{
					int Offset = PhaseLogic->GetOffset(Name, false);

					if (Offset == -1)
						continue;

					PhaseLogic->Get<TArray<FWeakObjectPtr>>(Offset).Add(Weak);
					++Filled;
				}
			}

			LOG_INFO(LogDev, "Aircraft26: put the bus into {} lists.", Filled);
			return Filled > 0;
		}

		if (AircraftsOffset == -1)
			return false;

		auto& Dest = PhaseLogic->Get<TArray<AActor*>>(AircraftsOffset);

		for (int i = 0; i < Aircrafts.Num(); ++i)
			Dest.Add(Aircrafts.at(i));

		return true;
	}

	inline UClass* GetAircraftClass(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, UObject* PhaseLogic)
	{
		for (UObject* Holder : { (UObject*)GameMode, (UObject*)GameState, PhaseLogic })
		{
			if (!Holder)
				continue;

			int Offset = Holder->GetOffset("AircraftClass", false);

			if (Offset != -1 && Holder->Get<UClass*>(Offset))
				return Holder->Get<UClass*>(Offset);
		}

		static auto BlueprintGeneratedClassClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");

		if (auto BP = FindObject<UClass>(L"/Game/Athena/Aircraft/AthenaAircraft.AthenaAircraft_C"))
			return BP;

		if (auto BP = LoadObject<UClass>(L"/Game/Athena/Aircraft/AthenaAircraft.AthenaAircraft_C", BlueprintGeneratedClassClass))
			return BP;

		return FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAircraft");
	}

	inline void SetFloat(UObject* Object, const std::string& Name, float Value)
	{
		int Offset = Object->GetOffset(Name, false);

		if (Offset != -1)
		{
			Object->Get<float>(Offset) = Value;
			LOG_INFO(LogDev, "Aircraft26: {} (0x{:x}) = {:.1f}", Name, Offset, Value);
		}
		else
			LOG_WARN(LogDev, "Aircraft26: no {} on the aircraft.", Name);
	}

	inline void SetInAircraft(AFortPlayerStateAthena* PlayerState, bool bInAircraft)
	{
		if (!PlayerState)
			return;

		static int Offset = PlayerState->GetOffset("bInAircraft", false);

		if (Offset == -1)
			return;

		static auto Mask = GetFieldMask(PlayerState->GetProperty("bInAircraft", false));
		PlayerState->SetBitfieldValue(Offset, Mask, bInAircraft);
	}

	inline bool IsInAircraft(AFortPlayerStateAthena* PlayerState)
	{
		static int Offset = PlayerState ? PlayerState->GetOffset("bInAircraft", false) : -1;
		return Offset != -1 && PlayerState->IsInAircraft();
	}

	// Gives the player a pawn under the bus and starts their skydive.
	inline void JumpPlayer(AFortPlayerControllerAthena* PlayerController)
	{
		if (!PlayerController)
			return;

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto PlayerState = PlayerController->GetPlayerStateAthena();

		SetInAircraft(PlayerState, false);

		if (!PlayerController->GetPawn())
			GameMode->RestartPlayer(PlayerController);

		auto Pawn = Cast<AFortPlayerPawn>(PlayerController->GetPawn());

		if (!Pawn)
		{
			LOG_WARN(LogDev, "Aircraft26: no pawn after jump.");
			return;
		}

		if (Bus)
		{
			auto Location = Bus->GetActorLocation();
			Location.Z -= 500;
			Pawn->TeleportTo(Location, FRotator());
		}

		if (!FishBots::Native::StartSkydive(Pawn, 25000.f))
			LOG_WARN(LogDev, "Aircraft26: could not start skydive.");

		Lategame26::OnJump(PlayerController, Pawn);

		// The client's glider check needs the pawn's cached ability system component, which it copies from the PlayerState.
		int PawnASCOffset = Pawn->GetOffset("AbilitySystemComponent", false);
		int PawnStateOffset = Pawn->GetOffset("PlayerState", false);
		LOG_INFO(LogDev, "Aircraft26: player jumped (pawn {}, PlayerState {}, ability system {}).", Pawn->GetName(),
			PawnStateOffset == -1 ? "unknown" : Pawn->Get<UObject*>(PawnStateOffset) ? "set" : "null",
			PawnASCOffset == -1 ? "unknown" : Pawn->Get<UObject*>(PawnASCOffset) ? "set" : "null");
	}

	// The bus's path, chosen in the lobby already so that the map can show it there.
	inline std::vector<uint8> PathInfo; // a FortniteGame.AircraftFlightInfo
	inline FVector PathStart{};
	inline double PathHeading = 0;
	inline bool bPathFromMap = false;

	inline int GetPathOffset(const char* Name)
	{
		return FindOffsetStruct("/Script/FortniteGame.AircraftFlightInfo", Name, false);
	}

	// The map draws its line from the game state's TeamFlightPaths, which nothing fills in on our server.
	inline void ShowPath(AFortGameStateAthena* GameState)
	{
		int Offset = GameState->GetOffset("TeamFlightPaths", false);

		if (Offset == -1 || PathInfo.size() <= 1 || !FMemory::Realloc)
		{
			LOG_WARN(LogDev, "Aircraft26: can't show the bus path on the map (0x{:x}, {}).", Offset, PathInfo.size());
			return;
		}

		auto& Paths = GameState->Get<TArray<uint8>>(Offset); // elements are PathInfo.size() bytes

		if (Paths.ArrayNum < 1)
		{
			Paths.Data = (uint8*)FMemory::Realloc(nullptr, PathInfo.size(), 0);
			Paths.ArrayNum = Paths.ArrayMax = 1;
		}

		memcpy(Paths.Data, PathInfo.data(), PathInfo.size());
		GameState->ForceNetUpdate();
		LOG_INFO(LogDev, "Aircraft26: the map gets the bus path (0x{:x}, {} paths) from {:.0f} {:.0f}, heading {:.0f}.", Offset, Paths.ArrayNum, (double)PathStart.X, (double)PathStart.Y, PathHeading);
	}

	inline void PlanPath(AFortGameStateAthena* GameState)
	{
		if (!PathInfo.empty())
			return;

		// A random one from the map info, like the native code does.
		int Size = FAircraftFlightInfo::GetStruct() ? FAircraftFlightInfo::GetStructSize() : 0;
		PathInfo.assign(Size ? Size : 1, 0);

		auto MapInfo = GameState->GetMapInfo();
		static int FlightInfosOffset = MapInfo ? MapInfo->GetOffset("FlightInfos", false) : -1;

		if (MapInfo && FlightInfosOffset != -1 && Size)
		{
			auto& FlightInfos = MapInfo->Get<TArray<uint8>>(FlightInfosOffset); // Elements are Size bytes.
			int Count = FlightInfos.Num();
			LOG_INFO(LogDev, "Aircraft26: {} flight paths in the map info (struct size 0x{:x}).", Count, Size);

			if (Count > 0)
			{
				memcpy(PathInfo.data(), (uint8*)FlightInfos.Data + (size_t)(std::rand() % Count) * Size, Size);
				bPathFromMap = true;
			}
		}

		// No map flight paths on 26.30: pick a random straight line across the island each match. A random heading,
		// shifted sideways by up to 40000 so it doesn't always pass the middle.
		std::random_device RandomDevice;
		std::mt19937 Rng(RandomDevice());
		PathHeading = std::uniform_real_distribution<double>(0.0, 360.0)(Rng);
		double Side = std::uniform_real_distribution<double>(-40000.0, 40000.0)(Rng);
		double Rad = PathHeading * 3.14159265358979 / 180.0;
		double DirX = std::cos(Rad), DirY = std::sin(Rad);
		PathStart = FVector(-DirX * 150000 - DirY * Side, -DirY * 150000 + DirX * Side, 40000);

		if (!bPathFromMap && Size)
		{
			auto SetFloatAt = [&](const char* Name, float Value) {
				if (int Offset = GetPathOffset(Name); Offset != -1)
					*(float*)(PathInfo.data() + Offset) = Value;
			};

			LOG_INFO(LogDev, "Aircraft26: random bus path, heading {:.0f} degrees, side offset {:.0f}.", PathHeading, Side);

			if (int Offset = GetPathOffset("FlightStartLocation"); Offset != -1)
				*(FVector*)(PathInfo.data() + Offset) = PathStart;

			if (int Offset = GetPathOffset("FlightStartRotation"); Offset != -1)
				*(FRotator*)(PathInfo.data() + Offset) = FRotator{ 0, (decltype(FRotator::Yaw))PathHeading, 0 };

			SetFloatAt("FlightSpeed", 5000.f);
			SetFloatAt("TimeTillDropStart", 10.f);
			SetFloatAt("TimeTillDropEnd", 60.f);
			SetFloatAt("TimeTillFlightEnd", 70.f);
		}

		ShowPath(GameState);
	}

	// With lategame the bus only crosses the first storm circle.
	inline void PlanLategame(AFortGameStateAthena* GameState)
	{
		if (PathInfo.size() <= 1 || !Lategame26::Begin(GameState, PathStart, PathHeading))
			return;

		auto Write = [&](const char* Name, auto Value) {
			if (int Offset = GetPathOffset(Name); Offset != -1)
				*(decltype(Value)*)(PathInfo.data() + Offset) = Value;
		};

		bPathFromMap = false;
		Write("FlightStartLocation", PathStart);
		Write("FlightStartRotation", FRotator{ 0, (decltype(FRotator::Yaw))PathHeading, 0 });
		Write("FlightSpeed", Lategame26::BusSpeed);
		Write("TimeTillDropStart", Lategame26::TillDrop);
		Write("TimeTillDropEnd", Lategame26::TillDropEnd);
		Write("TimeTillFlightEnd", Lategame26::TillEnd);
		ShowPath(GameState);
	}

	inline bool Start()
	{
		if (!IsSupported() || bStarted)
			return false;

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = GameMode ? Cast<AFortGameStateAthena>(GameMode->GetGameState()) : nullptr;
		auto PhaseLogic = GameState ? GameState->GetGamePhaseLogic() : nullptr;

		if (!PhaseLogic)
		{
			LOG_ERROR(LogDev, "Aircraft26: no GamePhaseLogic component.");
			return false;
		}

		bStarted = true;

		auto AircraftClass = GetAircraftClass(GameMode, GameState, PhaseLogic);

		if (!AircraftClass)
		{
			LOG_ERROR(LogDev, "Aircraft26: no aircraft class.");
			return false;
		}

		PlanPath(GameState);
		PlanLategame(GameState);
		int FlightInfoSize = PathInfo.size() > 1 ? (int)PathInfo.size() : 0;
		static int StartLocationOffset = GetPathOffset("FlightStartLocation"), StartRotationOffset = GetPathOffset("FlightStartRotation"), SpeedOffset = GetPathOffset("FlightSpeed");
		static int TillDropStartOffset = GetPathOffset("TimeTillDropStart"), TillDropEndOffset = GetPathOffset("TimeTillDropEnd"), TillFlightEndOffset = GetPathOffset("TimeTillFlightEnd");

		auto FloatAt = [&](int Offset, float Default) { return Offset == -1 || !FlightInfoSize ? Default : *(float*)(PathInfo.data() + Offset); };

		FVector StartLocation = StartLocationOffset != -1 && FlightInfoSize ? *(FVector*)(PathInfo.data() + StartLocationOffset) : PathStart;

		float TillDropStart = FloatAt(TillDropStartOffset, 10.f);
		float TillDropEnd = FloatAt(TillDropEndOffset, 60.f);
		float TillFlightEnd = FloatAt(TillFlightEndOffset, 70.f);

		if (TillDropEnd <= TillDropStart)
			TillDropEnd = TillDropStart + 50.f;

		if (TillFlightEnd < TillDropEnd)
			TillFlightEnd = TillDropEnd + 10.f;

		FRotator StartRotation{ 0, (decltype(FRotator::Yaw))PathHeading, 0 };

		if (bPathFromMap && StartRotationOffset != -1)
			StartRotation = *(FRotator*)(PathInfo.data() + StartRotationOffset);

		Bus = GetWorld()->SpawnActor<AActor>(AircraftClass, StartLocation, StartRotation.Quaternion(), FVector(1, 1, 1),
			CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));

		if (!Bus)
		{
			LOG_ERROR(LogDev, "Aircraft26: failed to spawn {}.", AircraftClass->GetFullName());
			return false;
		}

		float Time = Now();
		DropStartTime = Time + TillDropStart;
		DropEndTime = Time + TillDropEnd;
		FlightEndTime = Time + TillFlightEnd;

		int AircraftFlightInfoOffset = Bus->GetOffset("FlightInfo", false);

		if (AircraftFlightInfoOffset != -1 && FlightInfoSize)
			memcpy((uint8*)Bus + AircraftFlightInfoOffset, PathInfo.data(), FlightInfoSize);
		else
			LOG_WARN(LogDev, "Aircraft26: no FlightInfo on the aircraft.");

		SetFloat(Bus, "FlightStartTime", Time);
		SetFloat(Bus, "FlightEndTime", FlightEndTime);
		SetFloat(Bus, "DropStartTime", DropStartTime);
		SetFloat(Bus, "DropEndTime", DropEndTime);

		FishBots::OverrideAircraft = Bus;

		{
			auto& Path = FishBots::BusPath;
			double Yaw = StartRotation.Yaw * 3.14159265358979 / 180.0;
			float BotTime = FishBots::Now();
			Path.Start = StartLocation;
			Path.DirX = std::cos(Yaw);
			Path.DirY = std::sin(Yaw);
			Path.Speed = FloatAt(SpeedOffset, 5000.f);
			Path.StartTime = BotTime;
			Path.DropStart = BotTime + TillDropStart;
			Path.DropEnd = BotTime + TillDropEnd;
			Path.bValid = Path.Speed > 100;
		}

		TArray<AActor*> Aircrafts;
		Aircrafts.Add(Bus);

		if (!SetAircrafts(PhaseLogic, Aircrafts))
			LOG_WARN(LogDev, "Aircraft26: could not hand the aircraft to GamePhaseLogic.");

		// Map bus line: the client draws it from the aircraft's replicated FlightInfo. Push it out now and run the
		// OnRep functions the server would otherwise skip. Also log which path fields exist, for the next round.
		for (auto FnName : { "OnRep_FlightInfo", "OnRep_FlightStartTime" })
		{
			if (auto Fn = Bus->FindFunction(FnName))
				Bus->ProcessEvent(Fn);
		}

		if (auto Fn = PhaseLogic ? PhaseLogic->FindFunction("OnRep_Aircrafts") : nullptr)
			PhaseLogic->ProcessEvent(Fn);

		Bus->ForceNetUpdate();

		for (auto Name : { "FlightPaths", "FlightPathInfo", "AircraftPath", "AircraftPathStartLocation", "bAircraftIsLocked", "AircraftFlightPath", "Aircrafts" })
		{
			LOG_INFO(LogDev, "Aircraft26: path field {} phase logic 0x{:x} game state 0x{:x} bus 0x{:x}.", Name,
				PhaseLogic ? PhaseLogic->GetOffset(Name, false) : -1, GameState ? GameState->GetOffset(Name, false) : -1, Bus->GetOffset(Name, false));
		}

		// Players board the bus: no pawn, bInAircraft set so the client shows the bus camera and jump prompt.
		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto PlayerController = AlivePlayers.at(i);

			if (!PlayerController)
				continue;

			if (auto Pawn = PlayerController->GetPawn())
			{
				PlayerController->UnPossess();
				Pawn->K2_DestroyActor();
			}

			SetInAircraft(PlayerController->GetPlayerStateAthena(), true);
		}

		// Bots board like players before the phase changes: no pawn while riding. A pawn left near the bus was killed
		// by the phase change, and a pawn left on the warmup island is lost when the island unloads.
		for (auto B : FishBots::AllBots)
		{
			if (B && B->IsAlive())
				FishBots::BoardBus(B);
		}

		bool bPhaseSet = SetGamePhase(PhaseLogic, EAthenaGamePhase::Aircraft);

		LOG_INFO(LogDev, "Aircraft26: bus {} spawned at ({:.0f}, {:.0f}, {:.0f}); drop {:.1f}..{:.1f}, flight ends {:.1f} (now {:.1f}); "
			"map path {}; {} players boarded; phase set {}; GamePhase now {}.",
			Bus->GetFullName(), StartLocation.X, StartLocation.Y, StartLocation.Z, DropStartTime, DropEndTime, FlightEndTime, Time,
			bPathFromMap, AlivePlayers.Num(), bPhaseSet, (int)GameState->GetGamePhase());

		return true;
	}

	// World partition streams island cells in around players, so the island floor-loot spawners aren't there when
	// the normal floor-loot pass runs at startup ("0 island"). Every couple of seconds, turn any newly streamed-in
	// spawner into loot.
	inline void TickStreamedFloorLoot(AFortGameStateAthena* GameState)
	{
		static ULONGLONG NextCheck = 0;
		auto TickNow = GetTickCount64();

		if (TickNow < NextCheck)
			return;

		NextCheck = TickNow + 2000;

		// Not cached: the class lives in streamed cells and can be unloaded and reloaded at a new address.
		auto FloorLootClass = FindObject<UClass>(L"/Game/Athena/Environments/Blueprints/Tiered_Athena_FloorLoot_01.Tiered_Athena_FloorLoot_01_C");

		if (!FloorLootClass)
			return;

		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), FloorLootClass);

		if (Actors.Num() <= 0)
		{
			Actors.Free();
			return;
		}

		// Streamed actors that can't be destroyed would otherwise loot again every pass. Keyed by object index and
		// serial number, since a reloaded cell can reuse an old address.
		static std::unordered_set<uint64> Handled;
		static auto TierGroup = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaFloorLoot");
		int Spawned = 0;

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto CurrentActor = (ABuildingContainer*)Actors.at(i);

			if (!CurrentActor || CurrentActor->IsActorBeingDestroyed())
				continue;

			auto Item = GetItemByIndex(CurrentActor->InternalIndex);
			uint64 Key = (uint64(Item ? Item->SerialNumber : 0) << 32) | uint32(CurrentActor->InternalIndex);

			if (!Handled.insert(Key).second)
				continue;

			auto Offset = CurrentActor->GetLootSpawnLocation_Athena();
			auto Location = CurrentActor->GetActorLocation() + CurrentActor->GetActorForwardVector() * Offset.X
				+ CurrentActor->GetActorRightVector() * Offset.Y + CurrentActor->GetActorUpVector() * Offset.Z;

			auto Drops = PickLootDrops(TierGroup, GameState->GetWorldLevel(), -1, false);
			static int LoggedDrops = 0;

			if (LoggedDrops++ < 5)
				LOG_INFO(LogDev, "Streamed floor loot: {} drops picked for a spawner.", Drops.size());

			for (auto& LootDrop : Drops)
			{
				PickupCreateData CreateData;
				CreateData.bToss = true;
				CreateData.ItemEntry = LootDrop.ItemEntry;
				CreateData.SpawnLocation = Location;
				CreateData.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
				CreateData.bRandomRotation = true;
				CreateData.bShouldFreeItemEntryWhenDeconstructed = true;

				auto Pickup = AFortPickup::SpawnPickup(CreateData);
				static int Logged = 0;

				if (Logged++ < 5)
					LOG_INFO(LogDev, "Streamed floor loot: pickup {} for {} at ({:.0f}, {:.0f}, {:.0f}).", Pickup ? Pickup->GetFullName() : "FAILED",
						LootDrop.ItemEntry && LootDrop.ItemEntry->GetItemDefinition() ? LootDrop.ItemEntry->GetItemDefinition()->GetFullName() : "null", Location.X, Location.Y, Location.Z);
			}

			CurrentActor->K2_DestroyActor();
			Spawned++;
		}

		Actors.Free();

		if (Spawned)
			LOG_INFO(LogDev, "Streamed floor loot: spawned loot at {} island spawners.", Spawned);
	}

	inline AActor* GetBus() { return Bus; }

	inline void CallPhaseLogicEvent(UObject* PhaseLogic, const wchar_t* Name)
	{
		std::wstring Path = std::wstring(L"/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic.") + Name;
		auto Fn = FindObject<UFunction>(Path.c_str());

		if (!Fn)
		{
			LOG_WARN(LogDev, "Aircraft26: {} not found.", std::string(Path.begin(), Path.end()));
			return;
		}

		alignas(16) uint8 Params[0x40] = {};
		*(AActor**)Params = Bus;
		PhaseLogic->ProcessEvent(Fn, Params);
		LOG_INFO(LogDev, "Aircraft26: called {}.", std::string(Path.begin(), Path.end()));
	}

	inline bool bEnteredDropZone = false, bExitedDropZone = false;

	// What the client checks before it asks to jump: the bus must not be locked and it must not follow a skydive leader.
	// Both are replicated. Nothing we run sets them, so this is mostly a log for when jumping fails.
	inline void TickRide(AFortGameModeAthena* GameMode, UObject* PhaseLogic, float Time)
	{
		static float NextTick = 0.f;

		if (Time < DropStartTime || Time >= DropEndTime || Time < NextTick)
			return;

		NextTick = Time + 5.f;

		static int LockedOffset = PhaseLogic->GetOffset("bAircraftIsLocked", false);
		static auto LockedMask = LockedOffset != -1 ? GetFieldMask(PhaseLogic->GetProperty("bAircraftIsLocked", false)) : 0;
		bool bLocked = LockedOffset != -1 && PhaseLogic->ReadBitfieldValue(LockedOffset, LockedMask);

		if (bLocked)
			PhaseLogic->SetBitfieldValue(LockedOffset, LockedMask, false);

		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto PlayerController = AlivePlayers.at(i);

			if (!PlayerController || PlayerController->GetPawn())
				continue;

			static int LeaderOffset = PlayerController->GetOffset("SkydiveLeader", false);
			auto Leader = LeaderOffset != -1 ? PlayerController->Get<UObject*>(LeaderOffset) : nullptr;

			LOG_INFO(LogDev, "Bus ride: {} is still on the bus, {:.0f} s before the end; bus locked {}, skydive leader {}, in aircraft {}.",
				PlayerController->GetName(), DropEndTime - Time, bLocked, Leader ? Leader->GetName() : "none",
				IsInAircraft(PlayerController->GetPlayerStateAthena()));
		}
	}

	// True when an ability whose name contains Part is active on this ASC.
	inline bool IsAbilityActive(UObject* ASC, const std::string& Part)
	{
		static int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

		if (!ASC || ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || ActiveCountOffset == -1)
			return false;

		int SpecSize = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);

		for (int j = 0; j < Items.Num(); ++j)
		{
			auto Spec = (uint8*)Items.Data + (size_t)j * SpecSize;
			auto Ability = *(UObject**)(Spec + AbilityOffset);

			if (Ability && *(Spec + ActiveCountOffset) > 0 && Ability->GetName().find(Part) != std::string::npos)
				return true;
		}

		return false;
	}

	// Logs ability classes that have more than one spec on an ASC (a duplicated weapon or damage ability could
	// double damage). Logs each ASC once per distinct result.
	inline void LogDuplicateAbilities(UObject* ASC, const std::string& Who)
	{
		static int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static std::map<UObject*, std::string> Logged;

		if (!ASC || ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1)
			return;

		int SpecSize = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);
		std::map<std::string, int> Counts;

		for (int j = 0; j < Items.Num(); ++j)
		{
			auto Ability = *(UObject**)((uint8*)Items.Data + (size_t)j * SpecSize + AbilityOffset);

			if (Ability)
				Counts[Ability->GetName()]++;
		}

		std::string Dups;

		for (auto& [Name, Count] : Counts)
		{
			if (Count > 1)
				Dups += Name + " x" + std::to_string(Count) + ", ";
		}

		if (Logged[ASC] == Dups)
			return;

		Logged[ASC] = Dups;
		LOG_INFO(LogDev, "Abilities: {} has {} specs; duplicates: [{}]", Who, Items.Num(), Dups.empty() ? "none" : Dups);
	}

	// Weapon abilities pile up on 26.x: every equip grants the weapon's abilities again and the old ones are never
	// removed (GA_Ranged_GenericDamage x5, GAB_Melee_ImpactCombo x2), and each copy applies damage, so hits did 2x.
	// For each ability class with more than one spec, keep the one from the current weapon (or the newest) and clear
	// the rest. Only runs through the engine's reflected clear function; nothing happens if it isn't there.
	inline void ClearDuplicateAbilities(UObject* ASC, AActor* Pawn, const std::string& Who)
	{
		static int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);
		static int SourceOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "SourceObject", false);
		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static UFunction* ClearFn = nullptr;
		static bool bLookedForClear = false;

		if (!bLookedForClear && ASC)
		{
			bLookedForClear = true;

			for (auto Name : { "K2_ClearAbility", "BP_ClearAbility", "ClearAbility" })
			{
				if ((ClearFn = ASC->FindFunction(Name)))
					break;
			}

			LOG_INFO(LogDev, "Abilities: clear function {}", ClearFn ? ClearFn->GetName() : "not found, duplicates stay");
		}

		if (!ASC || !ClearFn || ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || HandleOffset == -1 || SourceOffset == -1)
			return;

		static auto CurrentWeaponOffset = Pawn ? Pawn->GetOffset("CurrentWeapon", false) : -1;
		auto CurrentWeapon = Pawn && CurrentWeaponOffset != -1 ? Pawn->Get<UObject*>(CurrentWeaponOffset) : nullptr;
		int SpecSize = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);

		// Ability class -> (spec index of the one to keep, whether it's from the current weapon)
		std::map<UObject*, std::pair<int, bool>> Keep;
		std::vector<int32> ToClear;

		auto SourceOf = [&](uint8* Spec) -> UObject*
		{
			auto Weak = (FWeakObjectPtr*)(Spec + SourceOffset);
			auto Object = Weak->Get();
			return Object && Object->InternalIndex == Weak->ObjectIndex ? Object : nullptr;
		};

		for (int j = 0; j < Items.Num(); ++j)
		{
			auto Spec = (uint8*)Items.Data + (size_t)j * SpecSize;
			auto Ability = *(UObject**)(Spec + AbilityOffset);

			if (!Ability)
				continue;

			bool bFromCurrent = CurrentWeapon && SourceOf(Spec) == CurrentWeapon;
			auto It = Keep.find(Ability);

			if (It == Keep.end())
			{
				Keep[Ability] = { j, bFromCurrent };
				continue;
			}

			// Prefer the current weapon's spec, otherwise the newest one.
			int Loser = j;

			if (bFromCurrent || !It->second.second)
			{
				Loser = It->second.first;
				It->second = { j, bFromCurrent };
			}

			auto LoserSpec = (uint8*)Items.Data + (size_t)Loser * SpecSize;

			if (ActiveCountOffset != -1 && *(LoserSpec + ActiveCountOffset) > 0)
				continue; // Never pull an ability that is running right now; try again next tick.

			ToClear.push_back(*(int32*)(LoserSpec + HandleOffset));
		}

		if (ToClear.empty())
			return;

		LOG_INFO(LogDev, "Abilities: clearing {} duplicate specs from {}.", ToClear.size(), Who);

		for (auto Handle : ToClear)
		{
			std::vector<uint8> Params(ClearFn->GetPropertiesSize() > 4 ? ClearFn->GetPropertiesSize() : 4, 0);
			*(int32*)Params.data() = Handle;
			ASC->ProcessEvent(ClearFn, Params.data());
		}
	}

	// Things every 26.x pawn needs on the server once:
	// - MaxShield 100: it's 0 unless set, and shield items then add nothing.
	// - Always tick the mesh's animation on the server, or montages never send the notify that heals, adds shield
	//   or throws (medkit, shield potion, firefly jar).
	inline void PreparePawn(AActor* Pawn)
	{
		static std::set<AActor*> Done;

		if (!Pawn || Done.count(Pawn))
			return;

		Done.insert(Pawn);

		static auto GetMaxShieldFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.GetMaxShield");
		float MaxShield = -1.f;

		if (GetMaxShieldFn)
			Pawn->ProcessEvent(GetMaxShieldFn, &MaxShield);

		if (MaxShield < 1.f)
			((AFortPawn*)Pawn)->SetMaxShield(100.f);

		static int MeshOffset = Pawn->GetOffset("Mesh", false);
		auto Mesh = MeshOffset != -1 ? Pawn->Get<UObject*>(MeshOffset) : nullptr;
		static int TickOptionOffset = Mesh ? Mesh->GetOffset("VisibilityBasedAnimTickOption", false) : -1;
		int OldOption = -1;

		if (Mesh && TickOptionOffset != -1)
		{
			OldOption = Mesh->Get<uint8>(TickOptionOffset);
			Mesh->Get<uint8>(TickOptionOffset) = 0; // EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones
		}

		LOG_INFO(LogDev, "PreparePawn: {} max shield {:.0f} -> {}, anim tick option {} -> 0.", Pawn->GetName(), MaxShield, MaxShield < 1.f ? 100 : (int)MaxShield, OldOption);
	}

	inline uint8 GetMovementModeOf(AActor* Pawn)
	{
		static auto CharacterMovementOffset = Pawn ? Pawn->GetOffset("CharacterMovement", false) : -1;
		auto Movement = CharacterMovementOffset != -1 ? Pawn->Get<UObject*>(CharacterMovementOffset) : nullptr;
		static int ModeOffset = Movement ? Movement->GetOffset("MovementMode", false) : -1;
		return Movement && ModeOffset != -1 ? Movement->Get<uint8>(ModeOffset) : 0;
	}

	// Logs a skydiving or gliding player's state every 2 s, to work out why the client refuses an early glider deploy.
	// Read only: bIsSkydiving is already right on the server through the whole dive (FISH's run, 2026-12-21 19:55).
	// Setting it whenever the movement mode was custom also caught sliding, which is custom movement too.
	inline void LogSkydiveState(AActor* Pawn)
	{
		if (!Pawn)
			return;

		static int SkydivingOffset = Pawn->GetOffset("bIsSkydiving", false);
		static int ParachuteOffset = Pawn->GetOffset("bIsParachuteOpen", false);

		if (SkydivingOffset == -1 || ParachuteOffset == -1)
			return;

		static auto SkydivingMask = GetFieldMask(Pawn->GetProperty("bIsSkydiving", false));
		static auto ParachuteMask = GetFieldMask(Pawn->GetProperty("bIsParachuteOpen", false));
		bool bSkydiving = Pawn->ReadBitfieldValue(SkydivingOffset, SkydivingMask);
		bool bParachute = Pawn->ReadBitfieldValue(ParachuteOffset, ParachuteMask);

		static float NextLog = 0.f;
		float Time = Now();

		if ((!bSkydiving && !bParachute) || Time < NextLog)
			return;

		NextLog = Time + 2.f;

		static int MovementOffset = Pawn->GetOffset("CharacterMovement", false);
		auto Movement = MovementOffset != -1 ? Pawn->Get<UObject*>(MovementOffset) : nullptr;
		static int CustomModeOffset = Movement ? Movement->GetOffset("CustomMovementMode", false) : -1;
		int CustomMode = Movement && CustomModeOffset != -1 ? Movement->Get<uint8>(CustomModeOffset) : -1;

		LOG_INFO(LogDev, "Skydive: {} mode {} custom {} height {:.0f} bIsSkydiving {} bIsParachuteOpen {}.", Pawn->GetName(), (int)GetMovementModeOf(Pawn), CustomMode, (double)Pawn->GetActorLocation().Z, bSkydiving, bParachute);
	}

	// Warmup on 26.30: the lobby pawn's stamina regen stays 0 (the match pawn gets 6.25), so the sprint blueprint
	// refuses and slide (which needs sprint) never starts. Fill in stamina regen ourselves until the bus.
	// Also logs which abilities stay active on each player, to find what locks actions up mid-match.
	inline void TickPlayers(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState)
	{
		static float NextTick = 0.f;
		float Time = Now();

		if (Time < NextTick)
			return;

		NextTick = Time + 1.f;

		Pickup26::Tick();

		bool bWarmup = GameState->GetGamePhase() == EAthenaGamePhase::Warmup;
		static std::map<UObject*, std::string> LastActive;
		// Bots need the same pawn setup. (Duplicate ability clearing was removed: it pulled Reload specs.)
		for (auto B : FishBots::AllBots)
		{
			if (!B || !B->IsAlive() || !FishBots::HasLivePawn(B) || !B->PlayerState)
				continue;

			PreparePawn(B->Pawn);
		}

		OldVending27::Tick();
		NavNames26::Tick(Time, !bWarmup);
		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto PlayerController = AlivePlayers.at(i);
			auto PlayerState = PlayerController ? Cast<AFortPlayerState>(PlayerController->GetPlayerState()) : nullptr;
			auto ASC = PlayerState ? (UObject*)PlayerState->GetAbilitySystemComponent() : nullptr;

			if (!ASC)
				continue;

			LogDuplicateAbilities(ASC, PlayerController->GetName());
			Leftovers26::Tick(ASC, PlayerController->GetPawn(), PlayerController->GetWorldInventory());
			Campfire26::Tick(PlayerController);
			Sprint22::Tick(ASC, PlayerController->GetName(), Time);
			VehicleWeapon26::Tick(PlayerController, Cast<AFortPlayerPawn>(PlayerController->GetPawn()));
			PreparePawn(PlayerController->GetPawn());
			MapLoad26::Tick(PlayerController, PlayerController->GetPawn(), Time);
			LogSkydiveState(PlayerController->GetPawn());

			// Did a potion actually give anything?
			if (auto ShieldPawn = Cast<AFortPawn>(PlayerController->GetPawn()))
			{
				static std::map<UObject*, std::pair<float, float>> LastVitals;
				std::pair<float, float> Vitals{ ShieldPawn->GetHealth(), ShieldPawn->GetShield() };
				auto& LastSeen = LastVitals[PlayerController];

				if (Vitals != LastSeen)
				{
					LOG_INFO(LogDev, "Vitals [{}]: health {:.0f} -> {:.0f}, shield {:.0f} -> {:.0f}.", PlayerController->GetName(), LastSeen.first, Vitals.first, LastSeen.second, Vitals.second);
					LastSeen = Vitals;
				}
			}

			// The warmup pawn is spawned while the client is still loading, and on 26.30 it never works fully
			// (pickaxe, tactical sprint, mantle; Jump never ends). The pawn from the bus jump works. So once the
			// client has been in for a few seconds, replace the warmup pawn with a fresh one in the same spot.
			// Disabled: since the swap, jump presses only ever reached the tactical sprint charged jump.
			if (false && bWarmup)
			{
				static std::map<UObject*, float> FirstSeen;
				static std::set<UObject*> Respawned;
				auto Pawn = Cast<AFortPlayerPawn>(PlayerController->GetPawn());

				if (Pawn && !Respawned.count(PlayerController))
				{
					if (!FirstSeen.count(PlayerController))
						FirstSeen[PlayerController] = Time;
					else if (Time - FirstSeen[PlayerController] >= 6.f && GetMovementModeOf(Pawn) == 1)
					{
						Respawned.insert(PlayerController);
						auto Location = Pawn->GetActorLocation();
						auto Rotation = Pawn->GetActorRotation();
						Pawn->K2_DestroyActor();
						GameMode->RestartPlayer(PlayerController);

						if (auto NewPawn = Cast<AFortPlayerPawn>(PlayerController->GetPawn()))
						{
							NewPawn->TeleportTo(Location, Rotation);
							LOG_INFO(LogDev, "Aircraft26: replaced {}'s warmup pawn with a fresh one.", PlayerController->GetName());
						}
						else
							LOG_WARN(LogDev, "Aircraft26: no pawn after replacing the warmup pawn.");
					}
				}
			}

			if (bWarmup)
			{
				static int SpawnedAttributesOffset = ASC->GetOffset("SpawnedAttributes", false);

				if (SpawnedAttributesOffset != -1)
				{
					auto& Sets = ASC->Get<TArray<UObject*>>(SpawnedAttributesOffset);

					for (int j = 0; j < Sets.Num(); ++j)
					{
						auto Set = Sets.at(j);
						int RegenOffset = Set ? Set->GetOffset("StaminaRegenRate", false) : -1;

						if (RegenOffset == -1)
							continue;

						// FGameplayAttributeData: vtable, BaseValue, CurrentValue.
						auto Regen = (float*)(__int64(Set) + RegenOffset + 8);

						if (Regen[1] <= 0.f)
						{
							Regen[0] = Regen[1] = 6.25f;

							int StaminaOffset = Set->GetOffset("Stamina", false);
							int MaxOffset = Set->GetOffset("MaxStamina", false);

							if (StaminaOffset != -1 && MaxOffset != -1)
							{
								auto Stamina = (float*)(__int64(Set) + StaminaOffset + 8);
								auto Max = (float*)(__int64(Set) + MaxOffset + 8);

								if (Max[1] > 0.f && Stamina[1] < Max[1])
									Stamina[0] = Stamina[1] = Max[1];
							}

							PlayerState->ForceNetUpdate();

							static int Logged = 0;

							if (Logged++ < 10)
								LOG_INFO(LogDev, "Aircraft26: warmup stamina regen was 0 on {}, set to 6.25.", Set->GetName());
						}
					}
				}
			}

			// Abilities that are active right now, logged when the list changes.
			static int ContainerOffset = ASC->GetOffset("ActivatableAbilities", false);
			static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
			static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
			static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
			static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

			if (ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || ActiveCountOffset == -1)
				continue;

			int SpecSize = SpecStruct->GetPropertiesSize();
			auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);
			std::string Active;

			for (int j = 0; j < Items.Num(); ++j)
			{
				auto Spec = (uint8*)Items.Data + (size_t)j * SpecSize;
				auto Ability = *(UObject**)(Spec + AbilityOffset);
				uint8 Count = *(Spec + ActiveCountOffset);

				if (Count > 0)
					Active += (Active.empty() ? "" : ", ") + (Ability ? Ability->GetName() : std::string("null")) + (Count > 1 ? " x" + std::to_string(Count) : "");
			}

			auto& Last = LastActive[PlayerController];

			// After an emote ends the client stopped firing and building (no weapon back in hand). Re-equip the
			// current weapon on the server so a fresh one replicates.
			if (Last.find("Emote") != std::string::npos && Active.find("Emote") == std::string::npos)
			{
				auto Pawn = Cast<AFortPawn>(PlayerController->GetPawn());
				auto Weapon = Pawn ? Pawn->GetCurrentWeapon() : nullptr;

				if (Pawn && Emotes26::IsSupported())
					Emotes26::Finish(Pawn);

				if (Weapon && Weapon->GetWeaponData())
				{
					auto WeaponData = Weapon->GetWeaponData();
					FGuid Guid = Weapon->GetItemEntryGuid(); // Copy: the old weapon goes away when we equip.
					Pawn->EquipWeaponDefinition(WeaponData, Guid);
					LOG_INFO(LogDev, "Emote ended: re-equipped {}.", ((UObject*)WeaponData)->GetName());
				}
				else
					LOG_INFO(LogDev, "Emote ended: no current weapon to re-equip.");
			}

			static int LoggedActive = 0;

			if (Active != Last && LoggedActive++ < 600)
			{
				Last = Active;
				LOG_INFO(LogDev, "Active abilities [{}]: {}", PlayerController->GetName(), Active.empty() ? "none" : Active);
			}
		}
	}

	// Sprinting into a closed door bashes it open, like the real game.
	inline void TickSprintDoors(AFortGameModeAthena* GameMode)
	{
		static float NextTick = 0.f, NextRefresh = 0.f;
		static std::vector<std::pair<int, int>> Doors; // object index, serial number
		float Time = Now();

		if (Time < NextTick)
			return;

		NextTick = Time + 0.15f;

		if (Time >= NextRefresh)
		{
			NextRefresh = Time + 3.f; // Houses stream in as players move; a 30 s refresh missed doors right after landing
			Doors.clear();

			static std::map<UClass*, bool> IsDoorClass;
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingActor::StaticClass()); // all buildings, for their roles

			int WrongRole = 0;
			int Copies = 0;
			std::string WrongRoleExample, CopyExample;

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);
				auto Class = Actor ? Actor->ClassPrivate : nullptr;

				if (!Class)
					continue;

				if (Net26::EnsureAuthority(Actor) && WrongRole++ == 0)
					WrongRoleExample = Actor->GetName();

				if (Fortnite_Version < 24 && Net26::ClearCopyFlag(Actor) && Copies++ == 0) // the later builds are put right while the map loads
					CopyExample = Actor->GetName();

				auto It = IsDoorClass.find(Class);

				if (It == IsDoorClass.end())
					It = IsDoorClass.emplace(Class, Actor->GetOffset("bDoorOpen", false) != -1).first;

				if (It->second)
				{
					auto Item = ChunkedObjects ? ChunkedObjects->GetItemByIndex(Actor->InternalIndex) : nullptr;

					if (Item)
						Doors.push_back({ Actor->InternalIndex, Item->SerialNumber });
				}
			}

			Actors.Free();

			static int RoleLogged = 0;

			if (WrongRole > 0 && RoleLogged++ < 60)
				LOG_INFO(LogDev, "Net26: took authority over {} buildings that had the client's role (such as {}).", WrongRole, WrongRoleExample);

			static int CopiesLogged = 0;

			if (Copies > 0 && CopiesLogged++ < 60)
				LOG_INFO(LogDev, "Net26: {} buildings counted as a client's copy and took no damage (such as {}); put right.", Copies, CopyExample);

			static int Logged = 0;

			if (Logged++ < 5 || Logged % 100 == 0)
				LOG_INFO(LogDev, "Aircraft26: {} doors for sprint-bashing.", Doors.size());
		}

		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto PlayerController = AlivePlayers.at(i);
			auto Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
			auto PlayerState = PlayerController ? Cast<AFortPlayerState>(PlayerController->GetPlayerState()) : nullptr;
			auto ASC = PlayerState ? (UObject*)PlayerState->GetAbilitySystemComponent() : nullptr;

			if (!Pawn || !ASC)
				continue;

			// The sprint ability showed as active for only a second of a whole run, so also count running at sprint
			// speed (walk/run tops out around 450 uu/s on 26.30, sprint is well above).
			static auto GetVelocityFn = FindObject<UFunction>(L"/Script/Engine.Actor.GetVelocity");
			FVector Velocity{};

			if (GetVelocityFn)
				Pawn->ProcessEvent(GetVelocityFn, &Velocity);

			double Speed2D = std::sqrt((double)Velocity.X * Velocity.X + (double)Velocity.Y * Velocity.Y);
			bool bSprinting = IsAbilityActive(ASC, "Sprint") || Speed2D > 520.0;

			if (!bSprinting)
				continue;

			auto Loc = Pawn->GetActorLocation();
			auto Forward = Pawn->GetActorForwardVector();
			static float NextDebug = 0.f;
			bool bDebugThisTick = Time >= NextDebug;
			static int DebugLines = 0;

			for (auto& [Index, Serial] : Doors)
			{
				auto Item = ChunkedObjects->GetItemByIndex(Index);
				auto Door = Item && Item->SerialNumber == Serial ? (AActor*)Item->Object : nullptr;

				if (!Door)
					continue;

				auto DoorLoc = Door->GetActorLocation();
				double DX = DoorLoc.X - Loc.X, DY = DoorLoc.Y - Loc.Y, DZ = DoorLoc.Z - Loc.Z;

				// The actor's origin is the wall piece's pivot (a corner), not the door: cheap check against the
				// origin first, then measure to the centre of the door's bounds.
				if (DX * DX + DY * DY > 600.0 * 600.0 || DZ > 600 || DZ < -600)
					continue;

				// Every wall and floor piece has bDoorOpen; only real doors have a door component.
				if (HasServerFixes() && !Net26::GetDoorComponent(Door))
					continue;

				static auto GetBoundsFn = FindObject<UFunction>(L"/Script/Engine.Actor.GetActorBounds");
				static int OriginOffset = FindOffsetStruct("/Script/Engine.Actor.GetActorBounds", "Origin", false);

				if (GetBoundsFn && OriginOffset > 0)
				{
					std::vector<uint8> Params(GetBoundsFn->GetPropertiesSize(), 0);
					Params[0] = 1; // bOnlyCollidingComponents
					Door->ProcessEvent(GetBoundsFn, Params.data());
					auto Center = *(FVector*)(Params.data() + OriginOffset);
					DX = Center.X - Loc.X; DY = Center.Y - Loc.Y; DZ = Center.Z - Loc.Z;
				}

				// Once a second, log the nearest candidate's numbers, to tune the checks below from a real run.
				if (bDebugThisTick && DebugLines < 120)
				{
					double Dist = std::sqrt(DX * DX + DY * DY);
					double Dot = Dist > 1.0 ? (DX * Forward.X + DY * Forward.Y) / Dist : 0.0;
					LOG_INFO(LogDev, "SprintDoor: {} speed {:.0f}, door {} centre {:.0f} away, dz {:.0f}, facing {:.2f}.", PlayerController->GetName(), Speed2D, Door->GetName(), Dist, DZ, Dot);
					++DebugLines;
					NextDebug = Time + 1.f;
					bDebugThisTick = false;
				}

				if (DX * DX + DY * DY > 200.0 * 200.0 || DZ > 200 || DZ < -200)
					continue;

				if (DX * Forward.X + DY * Forward.Y <= 0) // behind us
					continue;

				Net26::SetDoorOpen(Door, 1, "sprint bash", Pawn);
			}
		}
	}

	// After you die, watch the bots (FISH: makes bot behaviour easy to observe). Picks a random living bot and
	// moves to another one when it dies. Runs for human controllers with no pawn once the bus has left.
	// A live pawn (any FortPawn with health left). Checks the class first: a stale index can point at any object.
	inline bool IsLivePawn(AActor* Pawn)
	{
		return Pawn && Pawn->IsA(AFortPawn::StaticClass()) && !Pawn->IsPendingKillPending() && ((AFortPawn*)Pawn)->GetHealth() > 0.f;
	}

	// Pawns of alive bots, excluding Except. Only bots that play the match: henchmen, bosses and characters are player pawns too,
	// and a dead player got to watch one (12:49 on 25 December).
	inline std::vector<AActor*> GatherBotPawns(AActor* Except = nullptr)
	{
		std::vector<AActor*> BotPawns;
		auto Pawns = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerPawn::StaticClass());

		for (int j = 0; j < Pawns.Num(); ++j)
		{
			auto Pawn = (APawn*)Pawns.at(j);

			if (Pawn && Pawn != Except && FishBots::FindBotByPawn(Pawn) && IsLivePawn(Pawn) && Pawn->GetController())
				BotPawns.push_back(Pawn);
		}

		Pawns.Free();
		return BotPawns;
	}

	// The game sends dead players back to their lobby after two minutes, while others still play (25.30, 13:08 on 27 December).
	inline void KeepDeadPlayers(UObject* Rules)
	{
		if (!Rules || !HasServerFixes())
			return;

		int ModeOffset = Rules->GetOffset("ForceKickAfterDeathMode", false), TimeOffset = Rules->GetOffset("ForceKickAfterDeathTime", false);

		if (ModeOffset == -1 || Rules->Get<uint8>(ModeOffset) == 0)
			return;

		LOG_INFO(LogDev, "Spectate: {} sent dead players away after {:.0f} s (mode {}), turned off.", Rules->GetName(), TimeOffset != -1 ? Rules->Get<float>(TimeOffset) : -1.f, (int)Rules->Get<uint8>(ModeOffset));
		Rules->Get<uint8>(ModeOffset) = 0; // Disabled
	}

	// Lets dead players spectate other teams (bots). The client decides whether it can follow someone the moment it
	// dies, so this must be on before the first death, not 3 s after.
	inline void AllowSpectatingOtherTeams(AFortGameStateAthena* GameState)
	{
		auto GameMode = GetWorld() ? (UObject*)GetWorld()->GetGameMode() : nullptr;
		KeepDeadPlayers(GameMode);
		KeepDeadPlayers(GameState);
		KeepDeadPlayers(GameState ? (UObject*)GameState->GetCurrentPlaylist() : nullptr);
		int AllowOffset = GameMode ? GameMode->GetOffset("bAllowSpectateAfterDeath", false) : -1;

		if (AllowOffset != -1)
			GameMode->SetBitfieldValue(AllowOffset, GetFieldMask(GameMode->GetProperty("bAllowSpectateAfterDeath", false)), true);

		if (auto Playlist = GameState ? (UObject*)GameState->GetCurrentPlaylist() : nullptr)
		{
			int OtherTeamsOffset = Playlist->GetOffset("bAllowSpectateOtherTeams", false);

			if (OtherTeamsOffset != -1)
				Playlist->SetBitfieldValue(OtherTeamsOffset, GetFieldMask(Playlist->GetProperty("bAllowSpectateOtherTeams", false)), true);
		}
	}

	// Called from the death handler before the game tells the client it died: point its death spectating at a bot.
	inline void PrepareDeathSpectate(AActor* PlayerController, AFortGameStateAthena* GameState, AActor* DeadPawn)
	{
		if (!PlayerController)
			return;

		AllowSpectatingOtherTeams(GameState);
		auto BotPawns = GatherBotPawns(DeadPawn);
		static int SpectateTargetOffset = PlayerController->GetOffset("PlayerToSpectateOnDeath", false);

		if (BotPawns.empty() || SpectateTargetOffset == -1)
			return;

		auto Target = BotPawns[std::rand() % BotPawns.size()];
		PlayerController->Get<AActor*>(SpectateTargetOffset) = Target;
		LOG_INFO(LogDev, "Spectate: {} will spectate {} on death ({} bots alive).", PlayerController->GetName(), Target->GetName(), BotPawns.size());
	}

	inline void TickSpectateBots(AFortGameStateAthena* GameState)
	{
		static float NextTick = 0.f;
		float Time = Now();

		if (Time < NextTick || GameState->GetGamePhase() < EAthenaGamePhase::Aircraft)
			return;

		NextTick = Time + 1.f;

		static auto SetViewTargetFn = FindObject<UFunction>(L"/Script/Engine.PlayerController.SetViewTargetWithBlend");
		static int TargetParam = FindOffsetStruct("/Script/Engine.PlayerController.SetViewTargetWithBlend", "NewViewTarget", false);

		if (!SetViewTargetFn || TargetParam == -1)
			return;

		static std::map<UObject*, std::pair<int, int>> Watching; // controller -> pawn index, serial
		auto IsAlive = [](AActor* Pawn) { return IsLivePawn(Pawn); };

		static bool bAllowedSpectating = false;

		if (!bAllowedSpectating)
		{
			bAllowedSpectating = true;
			AllowSpectatingOtherTeams(GameState);
		}

		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());
		std::vector<AActor*> BotPawns;
		bool bGatheredBots = false;

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto PlayerController = (AFortPlayerControllerAthena*)Controllers.at(i);
			auto PlayerState = PlayerController ? Cast<AFortPlayerStateAthena>(PlayerController->GetPlayerState()) : nullptr;

			if (!PlayerController || PlayerController->GetPawn() || !PlayerState)
				continue;

			static int InAircraftOffset = PlayerState->GetOffset("bInAircraft", false);

			if (InAircraftOffset != -1 && PlayerState->ReadBitfieldValue(InAircraftOffset, GetFieldMask(PlayerState->GetProperty("bInAircraft", false))))
				continue;

			// Give the death a few seconds before switching the camera.
			static std::map<UObject*, float> DeadSince;

			if (!DeadSince.count(PlayerController))
				DeadSince[PlayerController] = Time;

			if (Time - DeadSince[PlayerController] < 3.f)
				continue;

			auto& Current = Watching[PlayerController];
			auto CurrentItem = ChunkedObjects ? ChunkedObjects->GetItemByIndex(Current.first) : nullptr;
			// {0, 0} is "none yet": object 0 also has serial 0 and isn't a pawn (reading its health crashed the server).
			auto CurrentPawn = Current.second != 0 && CurrentItem && CurrentItem->SerialNumber == Current.second ? (AActor*)CurrentItem->Object : nullptr;

			if (IsAlive(CurrentPawn))
				continue;

			if (!bGatheredBots)
			{
				bGatheredBots = true;
				BotPawns = GatherBotPawns();
			}

			if (BotPawns.empty())
				continue;

			auto Target = BotPawns[std::rand() % BotPawns.size()];
			auto TargetItem = ChunkedObjects->GetItemByIndex(Target->InternalIndex);
			Current = { Target->InternalIndex, TargetItem ? TargetItem->SerialNumber : 0 };

			// The game's own death spectating: allow other teams, point it at the bot, start it.
			AllowSpectatingOtherTeams(GameState);

			static int SpectateTargetOffset = PlayerController->GetOffset("PlayerToSpectateOnDeath", false);
			auto SpectateOnDeathFn = PlayerController->FindFunction("SpectateOnDeath");

			if (SpectateTargetOffset != -1)
				PlayerController->Get<AActor*>(SpectateTargetOffset) = Target;

			if (SpectateOnDeathFn && SpectateTargetOffset != -1)
				PlayerController->ProcessEvent(SpectateOnDeathFn);

			// And set the camera directly too, in case the native path picks someone else.
			std::vector<uint8> ParamsBuffer(((UStruct*)SetViewTargetFn)->GetPropertiesSize() + 16, 0);
			*(AActor**)(ParamsBuffer.data() + TargetParam) = Target;
			PlayerController->ProcessEvent(SetViewTargetFn, ParamsBuffer.data());

			LOG_INFO(LogDev, "Spectate: {} now watching {} ({} bots alive).", PlayerController->GetName(), Target->GetName(), BotPawns.size());
		}

		Controllers.Free();
	}

	// 22.40 to 24.40: the game runs its own bus, storm and match end, but players, loot and doors need the same help.
	// Where the game's own bus flies, so bots jump out of it near the place they picked.
	inline void ReadBusPath(AFortGameStateAthena* GameState)
	{
		auto& Path = FishBots::BusPath;

		if (Path.bValid || GameState->GetGamePhase() != EAthenaGamePhase::Aircraft)
			return;

		auto Aircraft = FishBots::GetAircraft();

		if (!Aircraft)
			return;

		static int InfoOffset = Aircraft->GetOffset("FlightInfo", false), StartOffset = GetPathOffset("FlightStartLocation"), RotationOffset = GetPathOffset("FlightStartRotation");
		static int SpeedOffset = GetPathOffset("FlightSpeed"), TimeOffset = Aircraft->GetOffset("FlightStartTime", false);
		static int DropStartOffset = Aircraft->GetOffset("DropStartTime", false), DropEndOffset = Aircraft->GetOffset("DropEndTime", false);

		if (InfoOffset == -1 || StartOffset == -1 || RotationOffset == -1 || SpeedOffset == -1 || TimeOffset == -1 || DropStartOffset == -1 || DropEndOffset == -1)
			return;

		auto Info = (uint8*)Aircraft + InfoOffset;
		float Speed = *(float*)(Info + SpeedOffset), Shift = FishBots::Now() - Now(); // the aircraft has the game state's clock

		if (!(Speed > 100.f) || !(Aircraft->Get<float>(DropEndOffset) > Aircraft->Get<float>(DropStartOffset)))
			return;

		double Yaw = (*(FRotator*)(Info + RotationOffset)).Yaw * 3.14159265358979 / 180.0;
		Path.Start = *(FVector*)(Info + StartOffset);
		Path.DirX = std::cos(Yaw);
		Path.DirY = std::sin(Yaw);
		Path.Speed = Speed;
		Path.StartTime = Aircraft->Get<float>(TimeOffset) + Shift;
		Path.DropStart = Aircraft->Get<float>(DropStartOffset) + Shift;
		Path.DropEnd = Aircraft->Get<float>(DropEndOffset) + Shift;
		Path.bValid = true;
		LOG_INFO(LogDev, "Bus: from {:.0f} {:.0f}, heading {:.0f}, speed {:.0f}, drops from {:.1f} to {:.1f}.", (double)Path.Start.X, (double)Path.Start.Y,
			Yaw * 180.0 / 3.14159265358979, Speed, Path.DropStart, Path.DropEnd);
	}

	inline void TickOlder()
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = GameMode ? Cast<AFortGameStateAthena>(GameMode->GetGameState()) : nullptr;

		if (!GameState || !Globals::bStartedListening)
			return;

		ReadBusPath(GameState);

		if (GameState->GetGamePhase() >= EAthenaGamePhase::Warmup && (GameMode->GetAlivePlayers().Num() > 0 || TestMode::IsOn()))
			TickStreamedFloorLoot(GameState);

		TickPlayers(GameMode, GameState);
		TickSprintDoors(GameMode);
		Net26::TickDoors();
		Net26::TickHits();
		AbilityTrace26::TickHeals();
		TickSpectateBots(GameState);

		if (Storm26::bGamesStormOff && GameState->GetGamePhase() == EAthenaGamePhase::SafeZones)
		{
			static bool bTimeChecked = false;

			if (!bTimeChecked)
			{
				bTimeChecked = true;
				int Offset = GameState->GetOffset("SafeZonesStartTime", false);
				float StartTime = Offset == -1 ? -1.f : GameState->Get<float>(Offset);
				LOG_INFO(LogZone, "Storm: the game has it start at {:.1f}, now it's {:.1f}.", StartTime, Now());

				if (StartTime <= 0.f)
					Storm26::SetStartTime(GameState, GameMode, Now());
			}

			Storm26::Tick(GameState, GameMode, Now());
		}
	}

	// Called every server tick (NetDriver::TickFlush).
	inline void Tick()
	{
		Watchdog26::Beat();
		EmptyItems26::Tick();
		AbilityTrace26::OnProjectile = FishBots::Blasts::OnProjectile;
		AbilityTrace26::OnProjectileHit = FishBots::Blasts::OnProjectileHit;

		if (!IsSupported())
		{
			if (HasServerFixes())
				TickOlder();

			return;
		}

		if (auto GS = Cast<AFortGameStateAthena>(GetWorld()->GetGameState()); GS && GS->GetGamePhase() >= EAthenaGamePhase::Warmup)
			TickStreamedFloorLoot(GS);

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = GameMode ? Cast<AFortGameStateAthena>(GameMode->GetGameState()) : nullptr;
		auto PhaseLogic = GameState ? GameState->GetGamePhaseLogic() : nullptr;

		if (!PhaseLogic)
			return;

		float Time = Now();

		// Gather the loot tables while the server is idle. Doing it on the first join (warmup floor loot in
		// HandleStartingNewPlayer) read game features that the join was still loading and crashed the server.
		{
			static float FirstTick = -1.f;
			static bool bPrewarmed = false;

			if (FirstTick < 0.f)
				FirstTick = Time;

			if (!bPrewarmed && Time - FirstTick >= 8.f && GameMode->GetAlivePlayers().Num() == 0)
			{
				bPrewarmed = true;
				LOG_INFO(LogDev, "Aircraft26: gathering loot tables before anyone joins.");
				PickLootDrops(UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaFloorLoot"), GameState->GetWorldLevel(), -1, false);
				LOG_INFO(LogDev, "Aircraft26: loot tables ready.");
			}
		}

		TickPlayers(GameMode, GameState);

		// Level diagnostics (doors/chests never reach clients: the server rejects every map cell the client loads).
		{
			static bool bLoggedLevels = false;
			static float LevelLogTime = -1.f;

			if (LevelLogTime < 0.f && GameMode->GetAlivePlayers().Num() > 0)
				LevelLogTime = Time + 20.f;

			if (!bLoggedLevels && LevelLogTime > 0.f && Time >= LevelLogTime)
			{
				bLoggedLevels = true;
				auto World = (UObject*)GetWorld();
				int StreamingOffset = World->GetOffset("StreamingLevels", false);
				int LevelsOffset = World->GetOffset("Levels", false);
				int Streaming = StreamingOffset == -1 ? -1 : World->Get<TArray<UObject*>>(StreamingOffset).Num();
				int Levels = LevelsOffset == -1 ? -1 : World->Get<TArray<UObject*>>(LevelsOffset).Num();
				LOG_INFO(LogDev, "Levels: world {} has {} streaming levels, {} levels.", World->GetFullName(), Streaming, Levels);

				if (StreamingOffset != -1)
				{
					auto& List = World->Get<TArray<UObject*>>(StreamingOffset);

					for (int i = 0; i < List.Num() && i < 8; ++i)
					{
						auto LS = List.at(i);
						int LoadedOffset = LS ? LS->GetOffset("LoadedLevel", false) : -1;
						auto Loaded = LoadedOffset != -1 ? LS->Get<UObject*>(LoadedOffset) : nullptr;
						LOG_INFO(LogDev, "Levels: streaming [{}] {} loaded {}", i, LS ? LS->GetFullName() : "null", Loaded && Loaded->GetOuter() ? Loaded->GetOuter()->GetName() : "no");
					}
				}

				if (LevelsOffset != -1)
				{
					auto& List = World->Get<TArray<UObject*>>(LevelsOffset);

					for (int i = 0; i < List.Num() && i < 8; ++i)
						LOG_INFO(LogDev, "Levels: level [{}] {}", i, List.at(i) && List.at(i)->GetOuter() ? List.at(i)->GetOuter()->GetName() : "null");
				}
			}
		}
		TickSprintDoors(GameMode);
		Net26::TickDoors();
		Net26::TickHits();
		AbilityTrace26::TickHeals();
		TickSpectateBots(GameState);

		if (!bStarted && bStartAsked.exchange(false))
		{
			Start();
			return;
		}

		if (!bStarted)
		{
			// The native code never ends warmup on 26.30, so start the bus when the countdown runs out.
			if (GameState->GetGamePhase() != EAthenaGamePhase::Warmup || GameMode->GetAlivePlayers().Num() <= 0 && !TestMode::IsOn())
				return;

			PlanPath(GameState);
			static int EndOffset = PhaseLogic->GetOffset("WarmupCountdownEndTime", false);

			if (EndOffset == -1)
				return;

			float End = PhaseLogic->Get<float>(EndOffset);

			if (End > 0.f && Time >= End)
			{
				LOG_INFO(LogDev, "Aircraft26: warmup countdown ended ({:.1f} >= {:.1f}), starting the bus.", Time, End);
				Start();
			}

			return;
		}

		// Drop zone events drive the "jump" prompt and the "last stop" banner on the client.
		if (!bEnteredDropZone && Time >= DropStartTime)
		{
			bEnteredDropZone = true;
			CallPhaseLogicEvent(PhaseLogic, L"OnAircraftEnteredDropZone");
		}

		TickRide(GameMode, PhaseLogic, Time);

		if (!bExitedDropZone && Time >= DropEndTime)
		{
			bExitedDropZone = true;
			CallPhaseLogicEvent(PhaseLogic, L"OnAircraftExitedDropZone");
		}

		// Storm: once the bus is done, arm the safe zones (StartSafeZones only sets SafeZonesStartTime) and move
		// to the SafeZones phase. storm26.h creates the storm circle when that time comes.
		static bool bStartedSafeZones = false;

		if (!bStartedSafeZones && Time >= FlightEndTime)
		{
			bStartedSafeZones = true;

			static auto StartSafeZonesAddr = RvaOnBuild(26.30, 0x8D18090) | KnownAddresses::Get("StartSafeZones");
			bool bArmed = false;

			if (StartSafeZonesAddr && GameState->GetMapInfo())
				bArmed = ((bool (*)(UObject*))StartSafeZonesAddr)(PhaseLogic);
			else if (!StartSafeZonesAddr)
				bArmed = Storm26::SetStartTime(GameState, PhaseLogic, Time); // 25.30

			LOG_INFO(LogDev, "Aircraft26: StartSafeZones -> {} (MapInfo {}).", bArmed, __int64(GameState->GetMapInfo()));

			if (bArmed)
			{
				SetGamePhase(PhaseLogic, EAthenaGamePhase::SafeZones);
				LOG_INFO(LogDev, "Aircraft26: GamePhase now {}.", (int)GameState->GetGamePhase());
			}

			if (Bus)
				FishBots::OverrideAircraft = Bus; // Still the bus for late bots.
		}

		if (bStartedSafeZones)
		{
			Storm26::Tick(GameState, PhaseLogic, Time);
			Victory26::Tick(GameMode, GameState, PhaseLogic, Time);
		}

		// Drop anyone still on the bus when the drop window closes.
		if (!bForcedDrop && Time >= DropEndTime)
		{
			bForcedDrop = true;

			auto& AlivePlayers = GameMode->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PlayerController = AlivePlayers.at(i);

				if (PlayerController && !PlayerController->GetPawn())
				{
					LOG_INFO(LogDev, "Aircraft26: drop window over, auto-dropping a player.");
					JumpPlayer(PlayerController);
				}
			}
		}
	}
}
