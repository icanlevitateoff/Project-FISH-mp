#pragma once

// 26.30 server: tells players about map pieces that broke while they were away. The game keeps a list of them for every
// player, but the code that sends it only runs with the replication graph, which we don't use. So a wall that a bot broke
// out of sight kept standing on the player's screen. Called by our own replication loop.

#include "reboot.h"
#include "finder.h"
#include "mapload26.h"
#include "Vector.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Destroyed26
{
	// The game's TSet and TMap in memory: an array of elements with holes, and a bit per element that is really there.
	struct FRawSet
	{
		uint8* Data;
		int Num;
		int Max;
		uint32 InlineBits[4];
		uint32* HeapBits;
		int NumBits;
		int MaxBits;

		template <typename F>
		void ForEach(int Stride, F Visit) const
		{
			auto Bits = HeapBits ? HeapBits : InlineBits;

			for (int i = 0; Data && i < Num && i < NumBits; ++i)
			{
				if (Bits[i / 32] & (1u << (i % 32)))
					Visit(Data + (size_t)i * Stride);
			}
		}
	};

	constexpr int DriverInfosOffset = 0x318; // TMap<network id, FActorDestructionInfo*>
	constexpr int ConnectionIdsOffset = 0x14B0; // TSet<network id>
	constexpr int ConnectionLevelsOffset = 0x1690; // ClientVisibleLevelNames, a TSet<FName> with 4 bytes per name in this exe. (0x1500 holds the levels that are about to be shown.)

	struct FPlayer { std::unordered_set<uint64> Sent; ULONGLONG Next = 0; };

	// The pieces of map this player has on screen, by the name of their package.
	inline std::unordered_set<uint32> GetShownLevels(UObject* Connection)
	{
		std::unordered_set<uint32> Levels;
		((FRawSet*)((uint8*)Connection + ConnectionLevelsOffset))->ForEach(0xC, [&](uint8* Element) { Levels.insert(*(uint32*)Element); });
		return Levels;
	}

	// Whether a player can be sent an actor. Its piece of map must be on their screen: otherwise their game can't find the
	// placed actor, gives up on it, and never hears of it again (ziplines, bounce plants).
	struct FShownCheck
	{
		std::unordered_set<uint32> Shown;
		std::unordered_map<UObject*, bool> Known;
		UObject* Persistent = nullptr;
		int Waiting = 0;

		FShownCheck(UObject* Connection)
		{
			if (std::abs(Fortnite_Version - 26.30) > 0.001)
				return;

			static int PersistentOffset = GetWorld()->GetOffset("PersistentLevel", false);
			Persistent = PersistentOffset != -1 ? GetWorld()->Get<UObject*>(PersistentOffset) : nullptr;
			Shown = GetShownLevels(Connection);
		}

		bool CanSend(AActor* Actor)
		{
			auto Level = Persistent ? Actor->GetOuter() : nullptr;

			if (!Level || Level == Persistent)
				return true;

			auto [Found, bNew] = Known.try_emplace(Level, true);

			if (bNew)
			{
				static auto LevelClass = FindObject<UClass>(L"/Script/Engine.Level");
				auto Package = (UObject*)Level->GetOutermost();
				Found->second = !Package || !LevelClass || !Level->IsA(LevelClass) || Shown.contains((uint32)Package->NamePrivate.ComparisonIndex.Value);
			}

			Waiting += !Found->second;
			return Found->second;
		}
	};

	inline void Send(UObject* Driver, UObject* Connection, const FVector& Viewpoint)
	{
		static auto SendInfo = (__int64(__fastcall*)(UObject*, UObject*, uint8*))RvaOnBuild(26.30, 0x5DCF0B4);
		static std::unordered_map<UObject*, FPlayer> Players;

		if (!SendInfo)
			return;

		auto& Player = Players[Connection];
		auto Time = GetTickCount64();

		if (Time < Player.Next)
			return;

		Player.Next = Time + 100;

		auto Levels = GetShownLevels(Connection);
		std::unordered_set<uint64> Wanted;
		((FRawSet*)((uint8*)Connection + ConnectionIdsOffset))->ForEach(0x10, [&](uint8* Element) { Wanted.insert(*(uint64*)Element); });

		if (Wanted.empty())
			return;

		struct FItem { double Distance; uint64 Id; uint8* Info; };
		std::vector<FItem> Items;
		int Away = 0;

		((FRawSet*)((uint8*)Driver + DriverInfosOffset))->ForEach(0x18, [&](uint8* Element) {
			auto Id = *(uint64*)Element;
			auto Info = *(uint8**)(Element + 8);

			if (!Info || !Wanted.contains(Id))
				return;

			auto Level = *(uint32*)(Info + 0x40);

			// A piece of map that was unloaded comes back whole, so tell the player again when it is shown again.
			if (Level && (!Levels.contains(Level) || MapLoad26::HiddenCells.contains(Level)))
			{
				Player.Sent.erase(Id);

				if (!Levels.contains(Level))
				{
					++Away;
					return;
				}
			}

			if (Player.Sent.contains(Id))
				return;

			auto At = (double*)(Info + 0x10);
			Items.push_back({ std::pow(At[0] - Viewpoint.X, 2) + std::pow(At[1] - Viewpoint.Y, 2) + std::pow(At[2] - Viewpoint.Z, 2), Id, Info });
		});

		MapLoad26::HiddenCells.clear();

		// Nearest first, a few at a time: the game removes thousands of pieces while it sets the map up.
		constexpr size_t PerTurn = 10;
		size_t Count = (std::min)(Items.size(), PerTurn);
		std::partial_sort(Items.begin(), Items.begin() + Count, Items.end(), [](const FItem& A, const FItem& B) { return A.Distance < B.Distance; });
		static int Total = 0;

		for (size_t i = 0; i < Count; ++i)
		{
			Player.Sent.insert(Items[i].Id);
			auto Bits = SendInfo(Driver, Connection, Items[i].Info);
			auto Name = (FString*)(Items[i].Info + 0x30);

			++Total;
			static FLogBudget Budget{ 30 };

			if (Budget.Take())
				LOG_INFO(LogDev, "Destroyed: told the player that {} is gone ({:.0f} m away, {} bits).", Name->Data.Data ? Name->ToString() : "something", std::sqrt(Items[i].Distance) / 100.0, (int)Bits);
		}

		static ULONGLONG NextLog = 0;

		if (Time >= NextLog)
		{
			NextLog = Time + 30000;
			LOG_INFO(LogDev, "Destroyed: {} pieces told so far, {} waiting to be sent, {} in map the player doesn't have loaded.", Total, Items.size() - Count, Away);
		}
	}
}
