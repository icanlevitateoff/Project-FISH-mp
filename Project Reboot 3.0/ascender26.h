#pragma once

// 26.30: ascenders. An ascender looks for the ground below it when it's made, and hangs its handle there. On our server the ground
// often isn't loaded yet at that moment, so the line goes 50 m down, through the floor, and the server passes that on to the
// players: no handle to grab at the bottom, only "slide down". So look again once somebody comes near. Both sides do.
// (-noascenders turns it off.)

#include "reboot.h"
#include "selftest.h"
#include "GameplayStatics.h"
#include <cmath>
#include <format>
#include <map>
#include <string>
#include <vector>

namespace Ascender26
{
	inline bool ReadMemory(const void* From, void* To, size_t Size)
	{
		__try
		{
			memcpy(To, From, Size);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// An actor kept in a field, as a pointer or as a weak one (index and serial number).
	inline UObject* GetActorIn(UObject* Object, const char* Name)
	{
		int Offset = Object->GetOffset(Name, false);
		UObject* Pointer = Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
		uint8 Header[0x28]{};

		if (!Pointer)
			return nullptr;

		if (ReadMemory(Pointer, Header, sizeof(Header)))
		{
			auto Item = GetItemByIndex(Pointer->InternalIndex);
			return Item && Item->Object == Pointer ? Pointer : nullptr;
		}

		int Index = (int)(uint64)Pointer, Serial = (int)((uint64)Pointer >> 32);
		auto Item = Index >= 0 && Serial ? GetItemByIndex(Index) : nullptr;
		return Item && Item->SerialNumber == Serial ? (UObject*)Item->Object : nullptr;
	}

	// Where an ascender's line begins and ends, from this side.
	inline std::string DescribeLine(UObject* Zipline)
	{
		auto At = SelfTest::GetLocation(Zipline);
		auto Text = std::format(" at {:.0f} {:.0f} {:.0f},", At.X, At.Y, At.Z);

		for (auto Name : { "StartPosition", "EndPosition", "InitialSplineEndLocation", "TargetSplineEndLocation", "CurrentHandleLocation" })
		{
			int Offset = Zipline->GetOffset(Name, false);
			double Place[3]{}; // 3 numbers of 8 bytes in this exe

			if (Offset != -1 && ReadMemory((uint8*)Zipline + Offset, Place, sizeof(Place)))
				Text += std::format(" {} {:.0f} {:.0f} {:.0f},", Name, Place[0], Place[1], Place[2]);
		}

		auto Floor = GetActorIn(Zipline, "FloorActor");
		return Text + " floor " + (Floor ? Floor->GetName() : "none");
	}

	struct FState
	{
		int Index = -1, Tries = 0;
	};

	// Players: where they are. The game of a player gets the line from the server, so that only writes down what it has.
	inline void Look(const std::vector<SelfTest::Loc3>& Players, bool bServer)
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-noascenders") != std::string::npos;
		static ULONGLONG Next = 0;
		static std::map<AActor*, FState> States;
		static FLogBudget Budget{ 30 };

		if (bOff || Players.empty() || GetTickCount64() < Next || !GetWorld())
			return;

		Next = GetTickCount64() + 1500;
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase");

		if (!Class)
			return;

		auto Ascenders = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

		for (int i = 0; i < Ascenders.Num(); ++i)
		{
			auto Ascender = Ascenders.at(i);

			if (!Ascender || Ascender->IsActorBeingDestroyed())
				continue;

			auto SetupFn = Ascender->GetOffset("FloorActor", false) != -1 ? Ascender->FindFunction("SetupAscender") : nullptr;

			if (!SetupFn) // a normal zipline
				continue;

			auto At = SelfTest::GetLocation(Ascender);
			bool bNear = false;

			for (auto& Player : Players)
				bNear |= std::hypot(Player.X - At.X, Player.Y - At.Y) < 5000.0;

			if (!bNear)
				continue;

			auto& State = States[Ascender];

			if (State.Index != Ascender->InternalIndex)
				State = { Ascender->InternalIndex };

			if (State.Tries >= 6 || GetActorIn(Ascender, "PawnUsingHandle")) // done, or somebody hangs on it
				continue;

			if (!bServer || GetActorIn(Ascender, "FloorActor"))
			{
				State.Tries = 6;

				if (Budget.Take())
					LOG_INFO(LogInit, "[Zipline] {}{}:{}.", Ascender->GetName(), bServer ? " is fine" : "", DescribeLine(Ascender));

				continue;
			}

			auto Before = DescribeLine(Ascender);
			uint8 Params[32]{}; // both false: look for the ground, and tell the others
			Ascender->ProcessEvent(SetupFn, Params);
			Ascender->ForceNetUpdate();
			++State.Tries;
			bool bFound = GetActorIn(Ascender, "FloorActor") != nullptr;

			if ((bFound || State.Tries == 1 || State.Tries == 6) && Budget.Take())
				LOG_INFO(LogInit, "[Zipline] {} had no floor (try {}). Before:{}. Now:{}.", Ascender->GetName(), State.Tries, Before, DescribeLine(Ascender));

			if (bFound)
				State.Tries = 6;
		}

		Ascenders.Free();
	}

	// The player's game.
	inline void TickLocal()
	{
		if (auto Pawn = SelfTest::GetLocalPawn())
			Look({ SelfTest::GetLocation(Pawn) }, false);
	}

	// Server.
	template <typename T>
	inline void Tick(T* Driver)
	{
		std::vector<SelfTest::Loc3> Players;
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? (UObject*)Connections.at(i)->GetPlayerController() : nullptr;

			if (auto Pawn = Controller ? SelfTest::GetObjectProp(Controller, "Pawn") : nullptr)
				Players.push_back(SelfTest::GetLocation(Pawn));
		}

		Look(Players, true);
	}
}
