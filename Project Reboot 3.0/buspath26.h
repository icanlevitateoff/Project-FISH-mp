#pragma once

// 26.30 and 25.30, the player's game: the bus's line on the map. The server sends the path (aircraft26.h, TeamFlightPaths of the game state).
// The map only draws it during some steps of the match, which the game works out by itself, or when a byte is set that isn't sent.
// Set that byte in the lobby and during the flight, and clear it afterwards. ("[Bus path]" lines in console.log)

#include "reboot.h"
#include "selftest.h"
#include <cmath>
#include <string>

namespace BusPath26
{
	constexpr int AlwaysDrawnOffset = 0x41; // in a FortniteGame.AircraftFlightInfo

	inline void TickLocal()
	{
		static bool bOff = !HasLateFixes(); // the byte is bVisiblePostAthenaAircraftPhase, at the same place on 25.30
		static int Size = bOff ? 0 : FindObject<UStruct>("/Script/FortniteGame.AircraftFlightInfo") ? FindObject<UStruct>("/Script/FortniteGame.AircraftFlightInfo")->GetPropertiesSize() : 0;
		static ULONGLONG Next = 0;
		static int LastPhase = -1, LastNum = -1, LastStep = -1;

		if (bOff || Size <= AlwaysDrawnOffset || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 500;

		auto GameState = SelfTest::GetObjectProp((UObject*)GetWorld(), "GameState");
		static auto LogicClass = FindObject<UClass>("/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic");
		static SelfTest::Params GetLogic("/Script/Engine.Actor.GetComponentByClass");
		int PathsOffset = GameState ? GameState->GetOffset("TeamFlightPaths", false) : -1;

		if (PathsOffset == -1 || !LogicClass || !GetLogic.Set<UClass*>("ComponentClass", LogicClass).Set<UObject*>("ReturnValue", nullptr).Call(GameState))
			return;

		auto Logic = GetLogic.Get<UObject*>("ReturnValue", nullptr);
		int PhaseOffset = Logic ? Logic->GetOffset("GamePhase", false) : -1, StepOffset = Logic ? Logic->GetOffset("GamePhaseStep", false) : -1;

		if (PhaseOffset == -1)
			return;

		auto& Paths = GameState->Get<TArray<uint8>>(PathsOffset); // elements are Size bytes
		int Phase = Logic->Get<uint8>(PhaseOffset), Step = StepOffset != -1 ? Logic->Get<uint8>(StepOffset) : -1;
		bool bShow = Phase == 2 || Phase == 3; // the lobby, the bus

		for (int i = 0; Paths.Data && i < Paths.Num() && i < 100; ++i)
			*((uint8*)Paths.Data + (size_t)i * Size + AlwaysDrawnOffset) = bShow;

		if (Phase != LastPhase || Step != LastStep || Paths.Num() != LastNum)
		{
			LOG_INFO(LogDev, "[Bus path] phase {} step {}, {} paths, {}.", Phase, Step, Paths.Num(), bShow ? "shown" : "hidden");
			LastPhase = Phase;
			LastStep = Step;
			LastNum = Paths.Num();
		}
	}
}
