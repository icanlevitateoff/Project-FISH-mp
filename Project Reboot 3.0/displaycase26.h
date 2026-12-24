#pragma once

// 26.x: the holo chests that open with keys stay empty. What they hold is decided by their blueprints, which nothing on our
// side has read yet. So write those scripts down once, in the lobby, where a pause of a second hurts nobody. Changes nothing
// in the game.

#include "reboot.h"
#include "bytecodedump26.h"
#include "FortGameStateAthena.h"
#include <map>
#include <string>

namespace DisplayCase26
{
	inline void DumpScripts()
	{
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		std::map<UObject*, UObject*> Classes; // and an object of each

		for (int i = 0; BlueprintClass && ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = ChunkedObjects->GetObjectByIndex(i);

			if (!Object || Object->ClassPrivate != BlueprintClass)
				continue;

			auto Name = Object->GetName();

			if (Name.find("KeysAndLocks_DisplayCase") != std::string::npos || Name == "BGA_KeysAndLocks_Lock_C" || Name.find("InteractSearch_DisplayCase") != std::string::npos)
				Classes.emplace(Object, nullptr);
		}

		for (int i = 0; !Classes.empty() && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = ChunkedObjects->GetObjectByIndex(i);

			if (!Object)
				continue;

			auto Found = Classes.find((UObject*)Object->ClassPrivate);

			// The class's default object only until a real one turns up.
			if (Found != Classes.end() && (!Found->second || Found->second->GetName().starts_with("Default__")))
				Found->second = Object;
		}

		LOG_INFO(LogDev, "Holo chests: {} kinds of case, lock and manager are loaded.", Classes.size());

		for (auto& [Class, Object] : Classes)
		{
			if (Object)
				BytecodeDump26::DumpClass(Object, true);
		}
	}

	// Once, 10 seconds after the first player is in the lobby.
	inline void Tick(AFortGameStateAthena* GameState)
	{
		static ULONGLONG Start = 0;
		static bool bDone = false;

		if (bDone || GameState->GetGamePhase() != EAthenaGamePhase::Warmup)
			return;

		if (!Start)
			Start = GetTickCount64();

		if (GetTickCount64() - Start < 10000)
			return;

		bDone = true;
		DumpScripts();
	}
}
