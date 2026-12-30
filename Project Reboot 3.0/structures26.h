#pragma once

// 26.30 server: map buildings fell apart after losing one small piece, and broken chests gave nothing.
//
// A placed piece joins the structural support system while it is being set up, and only if it is ours (ROLE_Authority).
// Pieces that stream in during a match arrive with the client's role, so they never joined. We fixed their role a few
// seconds later, too late: the game doesn't set a piece up twice. When a neighbour broke, they counted as unsupported and
// fell, and so did their neighbours. So give each piece its role before it is set up.

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "net26.h"
#include "BuildingContainer.h"
#include "Controller.h"
#include "Pawn.h"
#include "FortGameStateAthena.h"
#include "sendlist26.h"
#include "BuildingSMActor.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace Structures26
{
	// Structural setup of a building piece, from its component initialization.
	inline __int64(__fastcall* SetupOriginal)(ABuildingActor* Building, bool bForce) = nullptr;

	inline __int64 __fastcall SetupHook(ABuildingActor* Building, bool bForce)
	{
		static int Count = 0;

		if (Building && Net26::TakeEarlyAuthority(Building) && (++Count == 1 || Count % 5000 == 0))
			LOG_INFO(LogDev, "Structures: {} pieces got their role before setup (now {}).", Count, Building->GetName());

		return SetupOriginal(Building, bForce);
	}

	// Chests and ammo boxes drop their loot when broken. The game's own code for that ends in a loot function that does
	// nothing in this exe, so use ours. Marking the container as searched keeps the game from trying as well.
	inline void DropLoot(ABuildingContainer* Container, AController* InstigatedBy)
	{
		if (Container->IsAlreadySearched())
			return;

		static int NoDropOffset = Container->GetOffset("bDoNotDropLootOnDestruction", false);
		static auto NoDropMask = NoDropOffset != -1 ? GetFieldMask(Container->GetProperty("bDoNotDropLootOnDestruction", false)) : (uint8_t)0;

		if (NoDropOffset != -1 && Container->ReadBitfieldValue(NoDropOffset, NoDropMask))
			return;

		// Plain props can be containers too, with no loot of their own.
		auto Group = Container->GetSearchLootTierGroup();
		auto Name = Container->GetName();

		if (Name.contains("FloorLoot"))
			return;

		if ((Group.ComparisonIndex.Value <= 0 || !Group.ToString().starts_with("Loot_")) && !Name.contains("Chest") && !Name.contains("Ammo"))
			return;

		LOG_INFO(LogInteraction, "Structures: {} was broken, dropping its loot.", Name);
		Container->SpawnLoot(InstigatedBy ? Cast<AFortPawn>(InstigatedBy->GetPawn()) : nullptr);
		Container->SetAlreadySearched(true);
	}

	// ABuildingSMActor's death. Every destroyed piece comes through here.
	using DieFn = __int64(__fastcall*)(ABuildingActor* Building, float Damage, void* DamageTags, void* Momentum, void* HitInfo, AController* InstigatedBy,
		AActor* DamageCauser, void* EffectContext);
	inline DieFn DieOriginal = nullptr;

	inline __int64 __fastcall DieHook(ABuildingActor* Building, float Damage, void* DamageTags, void* Momentum, void* HitInfo, AController* InstigatedBy,
		AActor* DamageCauser, void* EffectContext)
	{
		if (Building && !Building->IsDestroyed())
		{
			// While the map loads, the game also "destroys" thousands of pieces that shouldn't be in this match, floor loot
			// spots and spare chests included. Those have no damage and nobody behind them, and must not drop anything. A
			// piece that falls because its support is gone probably looks the same, so log those once the bus is done.
			static FLogBudget Hits{ 100 }, Others{ 100 };
			bool bHit = Damage > 0.f || InstigatedBy || DamageCauser;
			auto GameState = bHit ? nullptr : Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

			if (bHit ? Hits.Take() : GameState && GameState->GetGamePhase() == EAthenaGamePhase::SafeZones && Others.Take())
			{
				auto Tag = DamageTags ? *(uint32**)DamageTags : nullptr; // names are 4 bytes in this exe
				LOG_INFO(LogDev, "Structures: {} was destroyed, damage {:.1f}, by {}, reason {}.", Building->GetName(), Damage, DamageCauser ? DamageCauser->GetName() : "nothing",
					Tag && *(int*)((uint8*)DamageTags + 8) > 0 ? FName(*Tag).ToString() : "none");
			}

			// A container that the game or our clean-up below takes away "kills itself" without damage. That gave loot too, and
			// covered the island in hundreds of pickups (21:46 run on 24 December).
			bool bBroken = Damage > 0.f || InstigatedBy || DamageCauser && DamageCauser != Building;

			if (auto Container = bBroken ? Cast<ABuildingContainer>(Building) : nullptr)
				DropLoot(Container, InstigatedBy);
		}

		return DieOriginal(Building, Damage, DamageTags, Momentum, HitInfo, InstigatedBy, DamageCauser, EffectContext);
	}

	// Map pieces vanished in front of players. When the server put away a part of the map, each building in it was treated as
	// if its health had run out, which killed everything attached to it: chests, trims, railings, props. Those deaths went to
	// players who still had that part on screen. Now only a building that is really destroyed takes its attachments with it.
	//
	// Pieces the game spawned itself (coolers, kegs, benches) belong to no part of the map, so they now stay, but the game
	// spawns them again when that part of the map comes back. See Tick.
	inline int UnloadedPieces = 0;
	inline void(__fastcall* EndPlayOriginal)(ABuildingActor* Building, int Reason) = nullptr;

	inline void __fastcall EndPlayHook(ABuildingActor* Building, int Reason)
	{
		if (Building && Reason == 3) // its part of the map is being unloaded
			++UnloadedPieces;

		EndPlayOriginal(Building, Reason);
	}

	inline bool KeepAttachedPieces()
	{
		if (std::string(GetCommandLineA()).find("-unloadkills") != std::string::npos)
		{
			LOG_INFO(LogDev, "Unload: left as it is (-unloadkills).");
			return false;
		}

		// cmp r14d, 4 / je: only "the game is quitting" skipped the deaths. Make it cmp r14d, 0 / jne: all but "destroyed" do.
		auto Code = (uint8*)RvaOnBuild(26.30, 0x11D1CF9);
		static const uint8 Expected[] = { 0x41, 0x83, 0xFE, 0x04, 0x0F, 0x84, 0x45, 0xFF, 0xFF, 0xFF };
		DWORD Old = 0;

		if (!Code || memcmp(Code, Expected, sizeof(Expected)) != 0 || !VirtualProtect(Code, sizeof(Expected), PAGE_EXECUTE_READWRITE, &Old))
		{
			LOG_WARN(LogDev, "Unload: could not change the code, unloaded map still takes attached pieces with it.");
			return false;
		}

		Code[3] = 0x00;
		Code[5] = 0x85;
		VirtualProtect(Code, sizeof(Expected), Old, &Old);
		FlushInstructionCache(GetCurrentProcess(), Code, sizeof(Expected));
		LOG_INFO(LogDev, "Unload: unloaded map no longer takes attached pieces with it.");
		return true;
	}

	// The same check on the builds before 26.30: cmp <register>, 4 / je becomes cmp <register>, 0 / jne.
	inline bool bKeptOnOlder = false;

	inline void KeepAttachedPiecesOnOlder()
	{
		if (std::string(GetCommandLineA()).find("-unloadkills") != std::string::npos)
			return;

		const std::vector<uint8> Long = { 0x83, 0xFE, 0x04, 0x0F, 0x84, 0x2C, 0xFF, 0xFF, 0xFF }, LongNew = { 0x83, 0xFE, 0x00, 0x0F, 0x85, 0x2C, 0xFF, 0xFF, 0xFF };
		const std::vector<uint8> Short = { 0x83, 0xFF, 0x04, 0x74, 0xDF }, ShortNew = { 0x83, 0xFF, 0x00, 0x75, 0xDF };

		bKeptOnOlder = Net26::PatchCode(RvaOnBuild(24.40, 0x1500AC4) | RvaOnBuild(25.30, 0xDDD354), Long, LongNew, "Unload");
		bKeptOnOlder |= Net26::PatchCode(RvaOnBuild(21.10, 0xD310F0) | RvaOnBuild(22.30, 0xE8EE34) | RvaOnBuild(22.40, 0x106B89C) | RvaOnBuild(23.30, 0x134E634) | RvaOnBuild(27.11, 0xFB7EFC) | RvaOnBuild(28.00, 0x15E8258) | RvaOnBuild(30.00, 0x146EB24), Short, ShortNew, "Unload");
	}

	struct FPiece { AActor* Actor; int Index; FVector At; };

	inline bool IsZipline(AActor* Actor)
	{
		auto Name = ((UObject*)Actor->ClassPrivate)->GetName();
		return Name.find("Zipline") != std::string::npos || Name.find("ZipLine") != std::string::npos;
	}

	// Vending machines, upgrade benches and bounty boards. The spot where one stands makes a new one each time that part of the map comes
	// back, and it can be of another kind, so they are all compared with each other (two in one spot, 25.30, 27 December).
	inline bool IsStation(AActor* Actor)
	{
		return ((UObject*)Actor->ClassPrivate)->GetName().find("StationProp_") != std::string::npos;
	}

	inline UObject* GetKind(AActor* Actor)
	{
		static UObject* Stations = nullptr; // one of their classes stands for all

		if (!IsStation(Actor))
			return (UObject*)Actor->ClassPrivate;

		if (!Stations)
			Stations = (UObject*)Actor->ClassPrivate;

		return Stations;
	}

	inline bool IsAlive(const FPiece& Piece)
	{
		return GetObjectByIndex(Piece.Index) == Piece.Actor && !Piece.Actor->IsActorBeingDestroyed();
	}

	// Every two seconds: removes second copies of pieces the game spawned. With both there, a slap barrel could be broken twice
	// for its shield (FISH, 24 December). The first one stays: players see it, and it remembers if it was opened or broken.
	inline void Tick()
	{
		static ULONGLONG Next = 0, NextLog = 0;
		static int Removed = 0;
		static std::unordered_map<UObject*, std::vector<FPiece>> Known; // by class
		static std::unordered_map<AActor*, int> Checked; // and its object index
		static int PersistentOffset = GetWorld()->GetOffset("PersistentLevel", false);
		static auto BuildingClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingActor");
		static auto WallClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingSMActor");
		auto Time = GetTickCount64();

		if (Time < Next || !EndPlayOriginal && !bKeptOnOlder || SendList26::ActorsOffset == -1 || PersistentOffset == -1 || !BuildingClass || !WallClass)
			return;

		Next = Time + 2000;
		auto Persistent = GetWorld()->Get<UObject*>(PersistentOffset);

		if (!Persistent)
			return;

		std::erase_if(Checked, [](auto& Pair) { return GetObjectByIndex(Pair.second) != Pair.first; });

		for (auto& [Class, Pieces] : Known)
			std::erase_if(Pieces, [](const FPiece& Piece) { return !IsAlive(Piece); });

		// Pieces that turn up together are meant to be there, even if they share a spot. So compare with earlier ones only.
		std::vector<FPiece> New;
		auto& Actors = *(SendList26::FActorArray*)((uint8*)Persistent + SendList26::ActorsOffset);

		for (int i = 0; i < Actors.Num; ++i)
		{
			auto Actor = Actors.Data[i];

			if (!Actor || !Checked.emplace(Actor, Actor->InternalIndex).second || !Actor->IsA(BuildingClass) || Actor->IsActorBeingDestroyed())
				continue;

			static int InstigatorOffset = Actor->GetOffset("Instigator", false);

			// What players build, throw or place may share a spot.
			if (InstigatorOffset != -1 && Actor->Get<UObject*>(InstigatorOffset) || Actor->IsA(WallClass) && ((ABuildingSMActor*)Actor)->IsPlayerPlaced())
				continue;

			auto At = Actor->GetActorLocation();

			if (std::abs(At.X) > 1 || std::abs(At.Y) > 1) // managers and the like sit at the origin
				New.push_back({ Actor, Actor->InternalIndex, At });
		}

		std::vector<FPiece> Copies;

		std::erase_if(New, [&](const FPiece& Piece) {
			auto& Pieces = Known[GetKind(Piece.Actor)];
			bool bStation = IsStation(Piece.Actor);
			double Reach = bStation ? 60 : 20;
			bool bCopy = std::any_of(Pieces.begin(), Pieces.end(), [&](const FPiece& Other) {
				return std::abs(Other.At.X - Piece.At.X) < Reach && std::abs(Other.At.Y - Piece.At.Y) < Reach && std::abs(Other.At.Z - Piece.At.Z) < Reach;
			});

			if (!bCopy)
			{
				if (bStation) // no two belong in one spot, not even when they turn up together
					Pieces.push_back(Piece);

				return bStation;
			}

			// A zipline that streams in again makes new poles and holds on to those, so there the old ones have to go.
			if (IsZipline(Piece.Actor))
			{
				std::erase_if(Pieces, [&](const FPiece& Other) {
					bool bSame = std::abs(Other.At.X - Piece.At.X) < 20 && std::abs(Other.At.Y - Piece.At.Y) < 20 && std::abs(Other.At.Z - Piece.At.Z) < 20;

					if (bSame)
						Copies.push_back(Other);

					return bSame;
				});

				return false;
			}

			Copies.push_back(Piece);
			return true;
		});

		for (auto& Piece : New)
			Known[GetKind(Piece.Actor)].push_back(Piece);

		static FLogBudget Names{ 5 };

		for (auto& Piece : Copies)
		{
			if (!IsAlive(Piece)) // went with another one
				continue;

			if (Names.Take())
				LOG_INFO(LogDev, "Unload: {} is a copy too many at {:.0f} {:.0f} {:.0f}, removing it.", Piece.Actor->GetName(), (double)Piece.At.X, (double)Piece.At.Y, (double)Piece.At.Z);

			if (auto Container = Cast<ABuildingContainer>(Piece.Actor))
				Container->SetAlreadySearched(true, false); // no loot from it

			Piece.Actor->K2_DestroyActor();
			++Removed;
		}

		if ((UnloadedPieces || Removed) && Time >= NextLog)
		{
			size_t Total = 0;

			for (auto& [Class, Pieces] : Known)
				Total += Pieces.size();

			NextLog = Time + 30000;
			LOG_INFO(LogDev, "Unload: {} building pieces unloaded so far, {} spawned ones on the map, {} second copies removed.", UnloadedPieces, Total, Removed);
		}
	}

	inline void Install()
	{
		auto SetupAddr = RvaOnBuild(26.30, 0x129D74C);
		auto DieAddr = RvaOnBuild(26.30, 0x3FA37C4);

		if (!SetupAddr || !DieAddr)
		{
			KeepAttachedPiecesOnOlder();
			return;
		}

		Hooking::MinHook::Hook((PVOID)SetupAddr, (PVOID)SetupHook, (PVOID*)&SetupOriginal, "BuildingStructuralSetup");
		Hooking::MinHook::Hook((PVOID)DieAddr, (PVOID)DieHook, (PVOID*)&DieOriginal, "BuildingDie");

		if (KeepAttachedPieces())
			Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x11D1C20), (PVOID)EndPlayHook, (PVOID*)&EndPlayOriginal, "BuildingEndPlay");
	}
}
