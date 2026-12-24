#pragma once

// 26.x: cars, animals and guards all come from Fortnite's living world manager, a component of the game state. On our server it
// never started, so none of them were there. This starts it. (-nolivingworld leaves it as it was.)

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "FortGameStateAthena.h"
#include "UObjectArray.h"
#include "FortPlaylistAthena.h"
#include "GameplayStatics.h"
#include <format>
#include <string>

namespace LivingWorld26
{
	inline __int64 (*InitializeOriginal)(UObject* Manager) = nullptr;

	inline __int64 InitializeHook(UObject* Manager)
	{
		static int Logged = 0;

		if (Logged++ < 10)
			LOG_INFO(LogDev, "LivingWorld: the manager {} is starting.", Manager ? Manager->GetName() : "null");

		return InitializeOriginal(Manager);
	}

	inline void Install()
	{
		if (auto Addr = RvaOnBuild(26.30, 0x9933A8C))
			Hooking::MinHook::Hook((PVOID)Addr, (PVOID)InitializeHook, (PVOID*)&InitializeOriginal, "LivingWorldInitialize");
	}

	// The manager's own "is this switched on" check. 1 yes, 0 no, -1 it crashed.
	inline int CallGate(bool (*Gate)(UObject*), UObject* Manager)
	{
		__try
		{
			return Gate(Manager) ? 1 : 0;
		}
		__except (1)
		{
			return -1;
		}
	}

	// The one in use is a blueprint, LagerManager_C, so look for it by its native class.
	inline UObject* FindManager(AFortGameStateAthena* GameState)
	{
		static auto ManagerClass = FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldManager");
		return ManagerClass ? (UObject*)GameState->GetComponentByClass(ManagerClass) : nullptr;
	}

	inline bool HasConfig(UObject* Manager) { return *(void**)((uint8*)Manager + 0x318) != nullptr; }

	// Runs the manager's own "the playlist is loaded" event again, which starts it. Its first try fails: either its on/off
	// value comes from a data table that didn't register on our server, or the event came before it was there.
	inline void Start(AFortGameStateAthena* GameState)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nolivingworld") != std::string::npos;
		static bool bDone = false;
		auto GateAddr = RvaOnBuild(26.30, 0x9939104);

		if (bOff || bDone || !GateAddr)
			return;

		auto Manager = FindManager(GameState);
		auto Playlist = GameState->GetCurrentPlaylist();

		if (!Manager || !Playlist)
			return;

		bDone = true;

		if (HasConfig(Manager))
		{
			LOG_INFO(LogDev, "LivingWorld: it is running already.");
			return;
		}

		auto Raw = (uint8*)Manager;
		int Gate = CallGate((bool (*)(UObject*))GateAddr, Manager);

		if (Gate == 0)
		{
			*(float*)(Raw + 0xD8) = 1.f; // LagerEnabled: a plain 1, without the table row and the row it remembers
			*(uint32*)(Raw + 0xE8) = 0;
			*(void**)(Raw + 0xF8) = nullptr;
			Gate = CallGate((bool (*)(UObject*))GateAddr, Manager);
			LOG_INFO(LogDev, "LivingWorld: it was switched off, now {}.", Gate);
		}

		static auto LoadedFn = FindObject<UFunction>(L"/Script/LagerRuntime.FortAthenaLivingWorldManager.OnCurrentPlaylistLoaded");

		if (Gate != 1 || !LoadedFn || LoadedFn->GetPropertiesSize() != 0x28)
		{
			LOG_WARN(LogDev, "LivingWorld: can't start it (switched on {}, event {}).", Gate, LoadedFn ? LoadedFn->GetPropertiesSize() : -1);
			return;
		}

		alignas(8) uint8 Parameters[0x28]{}; // the playlist's name (4 bytes in this exe) and its tags
		static int TagsOffset = Playlist->GetOffset("GameplayTagContainer", false);
		*(uint32*)Parameters = Playlist->NamePrivate.ComparisonIndex.Value;

		if (TagsOffset != -1)
			memcpy(Parameters + 8, (uint8*)Playlist + TagsOffset, 0x20); // only read by the event

		Manager->ProcessEvent(LoadedFn, Parameters);
		LOG_INFO(LogDev, "LivingWorld: started {} for {}, has its config {}.", Manager->GetName(), Playlist->GetName(), HasConfig(Manager));
	}

	// Once a minute: whether anything comes out of it.
	inline void LogResult(AFortGameStateAthena* GameState)
	{
		static ULONGLONG Next = 0;
		static auto VehicleClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");

		if (GetTickCount64() < Next || !VehicleClass || !RvaOnBuild(26.30, 1))
			return;

		Next = GetTickCount64() + 60000;
		auto Manager = FindManager(GameState);
		auto Cars = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VehicleClass);
		std::string Names;

		for (int i = 0; i < Cars.Num() && i < 8; ++i)
		{
			if (auto Car = Cars.at(i))
			{
				auto At = Car->GetActorLocation();
				Names += std::format(" {} ({:.0f} {:.0f} {:.0f})", Car->GetName(), (double)At.X, (double)At.Y, (double)At.Z);
			}
		}

		LOG_INFO(LogDev, "LivingWorld: {}, {} vehicles on the map:{}", !Manager ? "no manager" : HasConfig(Manager) ? "running" : "not running", Cars.Num(), Names.empty() ? " none" : Names);
		Cars.Free();
	}

	// Once per game phase, with a player in the match.
	inline void LogState(AFortGameStateAthena* GameState)
	{
		static int LastPhase = -1;
		int Phase = (int)GameState->GetGamePhase();
		auto GateAddr = RvaOnBuild(26.30, 0x9939104);

		if (!GateAddr || Phase == LastPhase)
			return;

		LastPhase = Phase;
		auto Manager = FindManager(GameState);

		if (!Manager)
		{
			LOG_INFO(LogDev, "LivingWorld: phase {}, the game state has no living world manager.", Phase);
			return;
		}

		auto Raw = (uint8*)Manager;
		auto Table = *(UObject**)(Raw + 0xE0); // LagerEnabled at 0xD8: value, then the curve table and row
		FName Row{};
		Row.ComparisonIndex.Value = *(uint32*)(Raw + 0xE8); // names are 4 bytes in this exe
		int Gate = CallGate((bool (*)(UObject*))GateAddr, Manager);

		LOG_INFO(LogDev, "LivingWorld: phase {}, {} ({}): switched on {}, value {}, table {}, row {}, game state role {}, playlist loaded {}, has its config {}.", Phase, Manager->GetName(),
			Manager->ClassPrivate->GetName(), Gate, *(float*)(Raw + 0xD8), Table ? Table->GetName() : "none", Row.ComparisonIndex.Value ? Row.ToString() : "none",
			(int)*((uint8*)GameState + 0x14C), (int)*((uint8*)GameState + 0x1228), *(void**)(Raw + 0x318) != nullptr);
	}
}
