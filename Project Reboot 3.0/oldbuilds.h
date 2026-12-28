#pragma once

// Builds before 11.00: logs what the older games do with the things that broke there (vehicles, the storm, cheat commands), so
// they can be fixed without the exe, whose code is packed on disk. Only TickExits and mountedturret.h change anything.

#include "reboot.h"
#include "Class.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "FortPlayerControllerAthena.h"
#include "FortSafeZoneIndicator.h"
#include "NetDriver.h"
#include "mountedturret.h"
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace OldBuilds
{
	inline bool IsOld() { return Fortnite_Version < 11 && Engine_Version < 425; } // From 4.25 on, properties are no longer objects.

	// "ObjectProperty" and so on, or "Function" on builds that keep functions in the same list. Properties are no objects from 12.10 on.
	inline std::string KindOf(void* Field)
	{
		auto Class = *(void**)(__int64(Field) + (Fortnite_Version >= 12.10 ? 8 : 0x10));
		return !Class ? "" : Fortnite_Version >= 12.10 ? ((FName*)Class)->ToString() : ((UObject*)Class)->GetName();
	}

	// The class's properties (with their place) and functions whose names hold one of the words. Each class once.
	inline void DumpFields(UClass* Class, const std::vector<std::string>& Words)
	{
		static std::set<UClass*> Dumped;

		for (; Class && Dumped.insert(Class).second; Class = (UClass*)Class->GetSuperStruct())
		{
			std::string Text;

			for (auto Field = *(void**)(__int64(Class) + Offsets::Children); Field; Field = GetNext(Field))
			{
				auto Name = GetFNameOfProp(Field)->ToString();
				bool bWanted = false;

				for (auto& Word : Words)
					bWanted |= Name.find(Word) != std::string::npos;

				if (!bWanted)
					continue;

				auto Kind = KindOf(Field);
				Text += Kind.find("Property") != std::string::npos ? std::format(" {} ({} 0x{:x})", Name, Kind, *(int*)(__int64(Field) + Offsets::Offset_Internal)) : std::format(" {}()", Name);
			}

			if (!Text.empty())
				LOG_INFO(LogDev, "Old build: {} has{}.", Class->GetName(), Text);
		}
	}

	// Called with everything a player interacts with.
	inline void OnInteract(AActor* Actor, AActor* Pawn)
	{
		static auto VehicleClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");

		if (!IsOld() || !Actor || !Pawn || !VehicleClass || !Actor->IsA(VehicleClass))
			return;

		DumpFields(Actor->ClassPrivate, { "Seat", "Exit", "Driver", "Passenger", "Pawn", "Physics" });
		DumpFields(Pawn->ClassPrivate, { "Vehicle", "Seat" });
	}

	// 4.x: a request to get out only removes the "in vehicle" effect from the player, and the game does nothing at all if that
	// effect is missing. Whoever still sits there half a second later is taken out directly.
	struct FExitRequest { AFortPlayerPawn* Pawn; AActor* Vehicle; ULONGLONG Time; };
	inline std::map<AActor*, FExitRequest> ExitRequests; // by the player's controller

	inline void WatchExitRequest(UObject* Object, UFunction* Function)
	{
		static auto RequestFn = []() -> UFunction*
		{
			for (auto Class : { L"FortPlayerControllerAthena", L"FortPlayerControllerZone", L"FortPlayerControllerGameplay", L"FortPlayerController" })
			{
				if (auto Found = FindObject<UFunction>((std::wstring(L"/Script/FortniteGame.") + Class + L".ServerAttemptExitVehicle").c_str()))
					return Found;
			}

			return nullptr;
		}();

		if (!RequestFn || Function != RequestFn || !IsOld())
			return;

		auto Controller = Cast<AFortPlayerController>(Object);
		auto Pawn = Controller ? Cast<AFortPlayerPawn>(Controller->GetPawn()) : nullptr;

		if (auto Vehicle = Pawn ? Pawn->GetVehicle() : nullptr)
			ExitRequests.try_emplace(Controller, FExitRequest{ Pawn, Vehicle, GetTickCount64() });
	}

	// Called when a player really gets out.
	inline void OnExit(AFortPlayerPawn* Pawn)
	{
		std::erase_if(ExitRequests, [&](const auto& Request) { return Request.second.Pawn == Pawn; });
	}

	inline void TickExits(AFortPlayerController* Controller, AFortPlayerPawn* Pawn)
	{
		auto Found = ExitRequests.find(Controller);

		if (Found == ExitRequests.end() || GetTickCount64() - Found->second.Time < 500)
			return;

		auto Request = Found->second;
		ExitRequests.erase(Found);

		if (Pawn != Request.Pawn || Pawn->GetVehicle() != Request.Vehicle)
			return;

		bool bForce = Fortnite_Version < 5;
		LOG_WARN(LogDev, "Old build: {} asked to get out of {} but is still in it{}.", Pawn->GetName(), Request.Vehicle->GetName(), bForce ? ", taking them out" : "");

		if (bForce)
			Pawn->ServerOnExitVehicle(ETryExitVehicleBehavior::ForceAlways);
	}

	inline void WatchPawn(AActor* Controller, AFortPlayerPawn* Pawn)
	{
		static std::map<AActor*, std::string> Last;
		static auto AttachFn = FindObject<UFunction>(L"/Script/Engine.Actor.GetAttachParentActor");
		static int MovementOffset = Pawn->GetOffset("CharacterMovement", false);
		auto Movement = MovementOffset != -1 ? Pawn->Get<UObject*>(MovementOffset) : nullptr;
		static int ModeOffset = Movement ? Movement->GetOffset("MovementMode", false) : -1;
		static int CustomOffset = Movement ? Movement->GetOffset("CustomMovementMode", false) : -1;
		struct { AActor* ReturnValue; } Attach{};

		if (AttachFn)
			Pawn->ProcessEvent(AttachFn, &Attach);

		auto Vehicle = Pawn->GetVehicle();
		auto State = std::format("vehicle {}, attached to {}, movement mode {}/{}", Vehicle ? Vehicle->GetName() : "none", Attach.ReturnValue ? Attach.ReturnValue->GetName() : "nothing",
			Movement && ModeOffset != -1 ? (int)Movement->Get<uint8>(ModeOffset) : -1, Movement && CustomOffset != -1 ? (int)Movement->Get<uint8>(CustomOffset) : -1);
		auto& Before = Last[Controller];
		static int Logged = 0;

		if (State != Before && Logged++ < 300)
			LOG_INFO(LogDev, "Old build: {}: {}.", Pawn->GetName(), State);

		Before = State;
	}

	inline void WatchStorm(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState)
	{
		static std::string Last;
		static bool bDumped = false;

		if (!bDumped)
		{
			bDumped = true;
			DumpFields(GameMode->ClassPrivate, { "SafeZone", "Storm" });
			DumpFields(GameState->ClassPrivate, { "SafeZone", "Storm", "GamePhase" });
		}

		static int PhaseOffset = GameMode->GetOffset("SafeZonePhase", false);
		static int SkipOffset = GameMode->GetOffset("bSkipSafeZones", false);
		static auto SkipMask = SkipOffset != -1 ? GetFieldMask(GameMode->GetProperty("bSkipSafeZones", false)) : 0;
		auto Indicator = GameMode->GetSafeZoneIndicator();
		static int RadiusOffset = Indicator ? Indicator->GetOffset("Radius", false) : -1;
		static int NextRadiusOffset = Indicator ? Indicator->GetOffset("NextRadius", false) : -1;
		auto Time = GameState->GetServerWorldTimeSeconds();
		auto State = std::format("game phase {}, zone {}, switched off {}", (int)GameState->GetGamePhase(), PhaseOffset != -1 ? GameMode->Get<int>(PhaseOffset) : -1,
			SkipOffset != -1 ? (int)GameMode->ReadBitfieldValue(SkipOffset, SkipMask) : -1);

		if (Indicator)
		{
			State += std::format(", starts shrinking at {:.0f}, done at {:.0f}, next radius {:.0f}", Indicator->GetSafeZoneStartShrinkTime(), Indicator->GetSafeZoneFinishShrinkTime(),
				NextRadiusOffset != -1 ? Indicator->Get<float>(NextRadiusOffset) : -1.f);
		}
		else
			State += ", no storm yet";

		static ULONGLONG NextLog = 0;

		if (State == Last && GetTickCount64() < NextLog)
			return;

		Last = State;
		NextLog = GetTickCount64() + 30000;
		LOG_INFO(LogDev, "Old build: storm at {:.0f} s: {}, radius {:.0f}.", Time, State, Indicator && RadiusOffset != -1 ? Indicator->Get<float>(RadiusOffset) : -1.f);
	}

	inline void Tick()
	{
		static ULONGLONG NextCheck = 0;

		if (!IsOld() || GetTickCount64() < NextCheck)
			return;

		NextCheck = GetTickCount64() + 250;
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = GameMode ? Cast<AFortGameStateAthena>(GameMode->GetGameState()) : nullptr;
		auto Driver = GetWorld()->GetNetDriver();

		if (!GameState || !Driver)
			return;

		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? Cast<AFortPlayerController>(Connections.at(i)->GetPlayerController()) : nullptr;

			if (auto Pawn = Controller ? Cast<AFortPlayerPawn>(Controller->GetPawn()) : nullptr)
			{
				WatchPawn(Controller, Pawn);
				TickExits(Controller, Pawn);
				MountedTurret::Tick(Pawn, Controller, true);
			}
		}

		if (GameState->GetGamePhase() >= EAthenaGamePhase::Aircraft)
			WatchStorm(GameMode, GameState);
	}
}
