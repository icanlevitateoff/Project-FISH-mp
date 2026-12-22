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
			static int LoggedHits = 0, LoggedOther = 0;
			bool bHit = Damage > 0.f || InstigatedBy || DamageCauser;
			auto GameState = bHit ? nullptr : Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

			if (bHit ? LoggedHits++ < 1000 : GameState && GameState->GetGamePhase() == EAthenaGamePhase::SafeZones && LoggedOther++ < 1000)
				LOG_INFO(LogDev, "Structures: {} was destroyed, damage {:.1f}, by {}.", Building->GetName(), Damage, DamageCauser ? DamageCauser->GetName() : "nothing");

			if (auto Container = bHit ? Cast<ABuildingContainer>(Building) : nullptr)
				DropLoot(Container, InstigatedBy);
		}

		return DieOriginal(Building, Damage, DamageTags, Momentum, HitInfo, InstigatedBy, DamageCauser, EffectContext);
	}

	inline void Install()
	{
		auto SetupAddr = RvaOnBuild(26.30, 0x129D74C);
		auto DieAddr = RvaOnBuild(26.30, 0x3FA37C4);

		if (!SetupAddr || !DieAddr)
			return;

		Hooking::MinHook::Hook((PVOID)SetupAddr, (PVOID)SetupHook, (PVOID*)&SetupOriginal, "BuildingStructuralSetup");
		Hooking::MinHook::Hook((PVOID)DieAddr, (PVOID)DieHook, (PVOID*)&DieOriginal, "BuildingDie");
	}
}
