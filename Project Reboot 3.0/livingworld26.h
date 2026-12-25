#pragma once

// 26.x: cars, animals and guards all come from Fortnite's living world manager, a component of the game state. On our server it
// never started, so none of them were there. This starts it. (-nolivingworld leaves it as it was.)

#include "reboot.h"
#include "bytecodedump26.h"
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
	inline bool bStarted = false; // it ran, well or not: usually long before anybody joins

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

	// The world it works in (CachedWorld). Nobody sets it on our server, and without it the manager gives up half way: it has a
	// config, but no density grid, and it turns away everything that wants to spawn something. (22:36 run on 24 December.)
	inline UObject*& GetCachedWorld(UObject* Manager) { return *(UObject**)((uint8*)Manager + 0x310); }

	inline bool HasConfig(UObject* Manager) { return *(void**)((uint8*)Manager + 0x318) != nullptr; }

	// The manager takes the size of the map from the game state's structural support system. When that isn't there it goes on
	// without its density grid, and then nothing is ever spawned. (24 December: started, but no grid and no cars.)
	inline bool HasGrid(UObject* Manager) { return *((uint8*)Manager + 0x890) & 1; }

	struct FMapBounds { double Min[3]; double Max[3]; bool bValid; };
	constexpr int BoundsOffset = 0x3E0;

	inline bool IsMapSizeKnown(AFortGameStateAthena* GameState)
	{
		static int SystemOffset = GameState->GetOffset("StructuralSupportSystem", false);
		auto System = SystemOffset == 0xCA0 ? GameState->Get<UObject*>(SystemOffset) : nullptr;
		return System && ((FMapBounds*)((uint8*)System + BoundsOffset))->bValid;
	}

	// Lends the game state a support system with the island's size for as long as the event runs, if it has no good one.
	struct FBorrowedBounds
	{
		UObject** Slot = nullptr;
		UObject* Before = nullptr;
		FMapBounds* Changed = nullptr;
		FMapBounds Old{};

		FBorrowedBounds(AFortGameStateAthena* GameState)
		{
			static int SystemOffset = GameState->GetOffset("StructuralSupportSystem", false);
			static auto SystemClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingStructuralSupportSystem");

			if (SystemOffset != 0xCA0 || !SystemClass)
			{
				LOG_WARN(LogDev, "LivingWorld: the support system is at 0x{:x}, not where it should be.", SystemOffset);
				return;
			}

			Slot = &GameState->Get<UObject*>(SystemOffset);
			Before = *Slot;
			auto System = Before ? Before : UGameplayStatics::SpawnObject(SystemClass, GameState);

			if (!System)
			{
				LOG_WARN(LogDev, "LivingWorld: no support system, and none could be made.");
				return;
			}

			auto Bounds = (FMapBounds*)((uint8*)System + BoundsOffset);
			LOG_INFO(LogDev, "LivingWorld: support system {}, map size known {}: {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}.", Before ? Before->GetName() : "missing", Bounds->bValid,
				Bounds->Min[0], Bounds->Min[1], Bounds->Min[2], Bounds->Max[0], Bounds->Max[1], Bounds->Max[2]);

			if (!Before || !Bounds->bValid || Bounds->Max[0] - Bounds->Min[0] < 10000)
			{
				Changed = Bounds;
				Old = *Bounds;
				*Bounds = { { -358144, -326400, -7680 }, { 345856, 313600, 23040 }, true };
			}

			*Slot = System;
		}

		~FBorrowedBounds()
		{
			if (Changed)
				*Changed = Old;

			if (Slot)
				*Slot = Before;
		}
	};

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

		// The size of the map is there a little later. Only do without it once somebody is in the lobby.
		if (GameState->GetGamePhase() < EAthenaGamePhase::Warmup && !IsMapSizeKnown(GameState))
			return;

		bDone = bStarted = true;

		if (HasGrid(Manager))
		{
			LOG_INFO(LogDev, "LivingWorld: it is running already.");
			return;
		}

		auto Raw = (uint8*)Manager;

		if (!GetCachedWorld(Manager))
		{
			LOG_INFO(LogDev, "LivingWorld: the manager had no world, giving it ours.");
			GetCachedWorld(Manager) = (UObject*)GetWorld();
			*(void**)(Raw + 0x318) = nullptr; // without a world it settled for a default config, so let it look again
		}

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

		{
			FBorrowedBounds Bounds(GameState);
			Manager->ProcessEvent(LoadedFn, Parameters);
		}

		BytecodeDump26::DumpClass(Manager); // what should set off its events, since nothing does
		LOG_INFO(LogDev, "LivingWorld: started {} for {}, has its config {}, has its grid {}.", Manager->GetName(), Playlist->GetName(), HasConfig(Manager), HasGrid(Manager));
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

		if (Manager)
		{
			auto Raw = (uint8*)Manager;
			LOG_INFO(LogDev, "LivingWorld: grid {}, {} tag grids, world {}, next at {:.1f}, flag {}, {} point providers.", HasGrid(Manager), *(int*)(Raw + 0x9E0),
				GetCachedWorld(Manager) != nullptr, *(float*)(Raw + 0x7A8), (int)Raw[0x7D1], *(int*)(Raw + 0x800));
		}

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
