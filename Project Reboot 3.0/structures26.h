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
#include "GameplayStatics.h"
#include <algorithm>
#include <cmath>
#include <string>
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
	// Pieces the game spawned itself (coolers, kegs) belong to no part of the map and died this way too, and the game spawns
	// new ones when that part comes back. They now stay, so a new one in the same place goes away again: the old one is what
	// players see, and it remembers if it was opened.
	struct FLeftBehind { AActor* Actor; int Index; UObject* Class; FVector At; };
	inline std::vector<FLeftBehind> LeftBehind;
	inline int UnloadedPieces = 0;

	constexpr int AttachedOffset = 0xA98; // AttachedBuildingActors
	inline void(__fastcall* EndPlayOriginal)(ABuildingActor* Building, int Reason) = nullptr;

	inline void __fastcall EndPlayHook(ABuildingActor* Building, int Reason)
	{
		if (Building && Reason == 3) // its part of the map is being unloaded
		{
			++UnloadedPieces;
			static int PersistentOffset = GetWorld()->GetOffset("PersistentLevel", false);
			auto Persistent = PersistentOffset != -1 ? GetWorld()->Get<UObject*>(PersistentOffset) : nullptr;
			auto& Attached = *(TArray<AActor*>*)((uint8*)Building + AttachedOffset);

			for (int i = 0; Persistent && i < Attached.Num() && i < 1000; ++i)
			{
				auto Child = Attached.at(i);

				if (Child && Child->GetOuter() == Persistent && !Child->IsActorBeingDestroyed())
					LeftBehind.push_back({ Child, Child->InternalIndex, Child->ClassPrivate, Child->GetActorLocation() });
			}
		}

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

	// Every two seconds: removes second copies of pieces that were left behind.
	inline void Tick()
	{
		static ULONGLONG Next = 0, NextLog = 0;
		static int Removed = 0;
		auto Time = GetTickCount64();

		if (Time < Next || !EndPlayOriginal)
			return;

		Next = Time + 2000;

		std::erase_if(LeftBehind, [](const FLeftBehind& Piece) { return GetObjectByIndex(Piece.Index) != Piece.Actor || Piece.Actor->IsActorBeingDestroyed(); });

		std::vector<UObject*> Classes;

		for (auto& Piece : LeftBehind)
		{
			if (std::find(Classes.begin(), Classes.end(), Piece.Class) == Classes.end())
				Classes.push_back(Piece.Class);
		}

		for (auto Class : Classes)
		{
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), (UClass*)Class);

			for (auto& Piece : LeftBehind)
			{
				if (Piece.Class != Class || Piece.Actor->IsActorBeingDestroyed())
					continue;

				for (int i = 0; i < Actors.Num(); ++i)
				{
					auto Actor = Actors.at(i);

					// Anything of its kind in the same place that isn't on the list came later.
					if (!Actor || Actor == Piece.Actor || Actor->ClassPrivate != Class || Actor->IsActorBeingDestroyed()
						|| std::any_of(LeftBehind.begin(), LeftBehind.end(), [&](const FLeftBehind& Other) { return Other.Actor == Actor; }))
						continue;

					auto At = Actor->GetActorLocation();

					if (std::abs(At.X - Piece.At.X) > 20 || std::abs(At.Y - Piece.At.Y) > 20 || std::abs(At.Z - Piece.At.Z) > 20)
						continue;

					if (auto Container = Cast<ABuildingContainer>(Actor))
						Container->SetAlreadySearched(true, false); // no loot from it

					Actor->K2_DestroyActor();
					++Removed;
				}
			}

			Actors.Free();
		}

		if (UnloadedPieces && Time >= NextLog)
		{
			NextLog = Time + 30000;
			LOG_INFO(LogDev, "Unload: {} building pieces unloaded so far, {} spawned ones left behind, {} second copies removed.", UnloadedPieces, LeftBehind.size(), Removed);
		}
	}

	inline void Install()
	{
		auto SetupAddr = RvaOnBuild(26.30, 0x129D74C);
		auto DieAddr = RvaOnBuild(26.30, 0x3FA37C4);

		if (!SetupAddr || !DieAddr)
			return;

		Hooking::MinHook::Hook((PVOID)SetupAddr, (PVOID)SetupHook, (PVOID*)&SetupOriginal, "BuildingStructuralSetup");
		Hooking::MinHook::Hook((PVOID)DieAddr, (PVOID)DieHook, (PVOID*)&DieOriginal, "BuildingDie");

		if (KeepAttachedPieces())
			Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x11D1C20), (PVOID)EndPlayHook, (PVOID*)&EndPlayOriginal, "BuildingEndPlay");
	}
}
