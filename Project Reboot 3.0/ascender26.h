#pragma once

// 26.30: ascenders. An ascender looks for the ground below it when it's made, and hangs its handle there. On our server the ground
// often isn't loaded yet at that moment, so the line goes 50 m down, through the floor, and the server passes that on to the
// players: no handle to grab at the bottom, only "slide down". So look again once somebody comes near. Both sides do.
// (-noascenders turns it off.)

#include "reboot.h"
#include "finder.h"
#include "selftest.h"
#include "Stack.h"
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

	// Whether a pawn is on a zipline or ascender now, by the state its game sent.
	inline bool IsRiding(UObject* Pawn)
	{
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		static int StateOffset = -2, RidingOffset = FindOffsetStruct("/Script/FortniteGame.ZiplinePawnState", "bIsZiplining", false);

		if (!Pawn || !PawnClass || !Pawn->IsA(PawnClass))
			return false;

		if (StateOffset == -2)
			StateOffset = Pawn->GetOffset("ZiplineState", false);

		return StateOffset == -1 || RidingOffset == -1 || *((bool*)Pawn + StateOffset + RidingOffset); // yes if we can't tell
	}

	// Server: an ascender breaks everything around its rider, and went on doing that for minutes after they got off (17:56 on
	// 26 December). Whatever makes it think they still ride, nobody who walks breaks things this way.
	inline void* BreakOriginal = nullptr;

	inline void BreakHook(UObject* Context, FFrame& Stack, void* Ret)
	{
		// ApplyStructureDamage(BuildingActor, DamageSource)
		auto Rider = Stack.Locals ? *(UObject**)(Stack.Locals + 8) : nullptr;
		static FLogBudget Budget{ 20 };

		if (Rider && !IsRiding(Rider))
		{
			if (Budget.Take())
				LOG_INFO(LogDev, "Ascender: {} wanted to break something around {}, who isn't riding.", Context->GetName(), Rider->GetName());

			return;
		}

		((void(*)(UObject*, FFrame&, void*))BreakOriginal)(Context, Stack, Ret);
	}

	inline void HookBreaking(UObject* Ascender)
	{
		auto Function = Ascender->FindFunction("ApplyStructureDamage");

		if (!Function || Function->GetFunc() == (void*)BreakHook || BreakOriginal && Function->GetFunc() != BreakOriginal)
			return;

		BreakOriginal = Function->GetFunc();
		Function->GetFunc() = (void*)BreakHook;
		LOG_INFO(LogDev, "Ascender: watching what {} breaks.", ((UObject*)Ascender->ClassPrivate)->GetName());
	}

	// Server: takes riders who got off a while ago off the ascender's own lists.
	inline void ForgetRiders(UObject* Ascender)
	{
		struct FWeak { int Index, Serial; };
		static std::map<std::pair<UObject*, int>, ULONGLONG> OffSince;
		static FLogBudget Budget{ 30 };
		static int UserOffset = Ascender->GetOffset("PawnUsingHandle", false), LockedOffset = Ascender->GetOffset("RotationLockedPawns", false);

		auto IsOver = [&](const FWeak& Weak) {
			auto Item = Weak.Index >= 0 && Weak.Serial ? GetItemByIndex(Weak.Index) : nullptr;
			auto Pawn = Item && Item->SerialNumber == Weak.Serial ? (UObject*)Item->Object : nullptr;

			if (!Pawn)
				return false;

			auto Known = OffSince.try_emplace({ Ascender, Weak.Index }, 0).first;

			if (IsRiding(Pawn))
				Known->second = 0;
			else if (!Known->second)
				Known->second = GetTickCount64();
			else if (GetTickCount64() - Known->second >= 1400)
			{
				if (Budget.Take())
					LOG_INFO(LogDev, "Ascender: {} still held on to {}, who got off.", Ascender->GetName(), Pawn->GetName());

				OffSince.erase(Known);
				return true;
			}

			return false;
		};

		if (UserOffset != -1)
		{
			auto& User = *(FWeak*)((uint8*)Ascender + UserOffset);

			if (IsOver(User))
				User = { -1, 0 };
		}

		if (LockedOffset != -1)
		{
			auto& Locked = *(TArray<FWeak>*)((uint8*)Ascender + LockedOffset);

			for (int i = Locked.Num() - 1; i >= 0 && Locked.Num() <= 64; --i)
			{
				if (!IsOver(Locked.at(i)))
					continue;

				Locked.at(i) = Locked.at(Locked.Num() - 1);
				--Locked.ArrayNum;
			}
		}
	}

	// Server, before 26.30: tells the ascender who hangs on its handle, with the game's own function, which also tells the players. Their game
	// then shows the handle above the rider and plays its sounds. Nobody told it there (FISH, 13:05 on 27 December).
	inline void TellHandle(UObject* Pawn)
	{
		static auto SetPawnUsingHandle = (void(__fastcall*)(UObject* Ascender, UObject* Pawn))(RvaOnBuild(25.30, 0xA47AB7C) | RvaOnBuild(24.40, 0xB1FE418) | RvaOnBuild(23.30, 0x726F3F0) | RvaOnBuild(22.30, 0x690CD64));
		static std::map<int, std::pair<UObject*, int>> HeldBy; // by the pawn's index: the ascender and its index
		static FLogBudget Budget{ 30 };

		if (!SetPawnUsingHandle || !Pawn)
			return;

		auto Set = [&](UObject* Ascender, UObject* User) {
			auto Before = GetActorIn(Ascender, "PawnUsingHandle");

			if (Before == User || !User && Before != Pawn) // somebody else has it by now
				return;

			SetPawnUsingHandle(Ascender, User);
			auto Now = GetActorIn(Ascender, "PawnUsingHandle");

			if (Budget.Take())
				LOG_INFO(LogDev, "Ascender: {} was held by {}, now by {}.", Ascender->GetName(), Before ? Before->GetName() : "nobody", Now ? Now->GetName() : "nobody");
		};

		auto Zipline = IsRiding(Pawn) ? GetActorIn(Pawn, "ZiplineState") : nullptr;
		bool bAscender = Zipline && Zipline->GetOffset("FloorActor", false) != -1 && Zipline->GetOffset("PawnUsingHandle", false) != -1;
		auto Held = HeldBy.find(Pawn->InternalIndex);

		if (Held != HeldBy.end() && (!bAscender || Held->second.first != Zipline))
		{
			auto [Ascender, Index] = Held->second;
			HeldBy.erase(Held);

			if (GetObjectByIndex(Index) == Ascender)
				Set(Ascender, nullptr);
		}

		if (bAscender)
		{
			HeldBy[Pawn->InternalIndex] = { Zipline, Zipline->InternalIndex };
			Set(Zipline, Pawn);
		}
	}

	struct FState
	{
		int Index = -1, Tries = 0;
	};

	// Players: where they are. The game of a player gets the line from the server, so that only writes down what it has.
	inline void Look(const std::vector<SelfTest::Loc3>& Players, bool bServer)
	{
		static bool bOff = !HasRides() || std::string(GetCommandLineA()).find("-noascenders") != std::string::npos;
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

			if (bServer)
			{
				HookBreaking(Ascender);
				ForgetRiders(Ascender);
			}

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
