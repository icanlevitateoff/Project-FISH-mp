#pragma once

// 26.x: cars, animals and guards all come from Fortnite's living world manager, a component of the game state. On our server it
// never starts. This only logs which of its own checks says no, it changes nothing.

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "FortGameStateAthena.h"
#include "UObjectArray.h"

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

	inline UObject* FindManager(UObject* GameState)
	{
		for (int i = 0; ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = ChunkedObjects->GetObjectByIndex(i);

			if (Object && Object->OuterPrivate == GameState && Object->ClassPrivate && Object->ClassPrivate->GetName().find("LivingWorldManager") != std::string::npos)
				return Object;
		}

		return nullptr;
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
