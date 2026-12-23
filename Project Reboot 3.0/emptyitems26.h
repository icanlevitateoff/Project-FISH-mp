#pragma once

// 26.x: throwing the last remote explosive leaves an empty item in the slot, because the detonator is on the same item
// (AFortInventory::RemoveItem keeps it). Nothing in the game takes it away after the detonation, so do that here once none
// of the explosives are left. An empty Med-Mist is the same: the game's server would remove it, ours kept it in its slot.

#include "reboot.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawn.h"
#include "FortWorldItemDefinition.h"
#include "GameplayStatics.h"
#include <map>
#include <vector>

namespace EmptyItems26
{
	inline bool IsRemoteExplosive(UFortItemDefinition* Definition)
	{
		return Definition && ((UObject*)Definition)->GetName() == "Athena_C4";
	}

	inline bool IsAnyExplosivePlaced()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActor");

		if (!Class)
			return false;

		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
		bool bFound = false;

		for (int i = 0; i < Actors.Num() && !bFound; ++i)
			bFound = Actors.at(i) && !Actors.at(i)->IsActorBeingDestroyed() && Actors.at(i)->ClassPrivate && ((UObject*)Actors.at(i)->ClassPrivate)->GetName().find("BGA_Athena_C4") != std::string::npos;

		Actors.Free();
		return bFound;
	}

	inline void Remove(AFortPlayerControllerAthena* PlayerController, AFortInventory* Inventory, const FGuid& Guid, bool bInHand)
	{
		bool bUpdate = false;

		if (bInHand)
		{
			if (auto Pickaxe = Inventory->GetPickaxeInstance())
			{
				PlayerController->ServerExecuteInventoryItemHook(PlayerController, Pickaxe->GetItemEntry()->GetItemGuid());
				PlayerController->ClientEquipItem(Pickaxe->GetItemEntry()->GetItemGuid(), true);
			}
		}

		Inventory->RemoveItem(Guid, &bUpdate, 0, true, true);

		if (bUpdate)
			Inventory->Update();
	}

	// The Med-Mist in the player's hand, once it has sprayed its last.
	inline void WatchSpray(AFortPlayerControllerAthena* PlayerController, AFortInventory* Inventory)
	{
		struct FSpray { FGuid Guid{}; int Ammo = -1; bool bWasFull = false; int EmptyLooks = 0; };
		static std::map<UObject*, FSpray> Sprays;
		static int Logged = 0;
		auto Pawn = PlayerController->GetMyFortPawn();
		auto Weapon = Pawn ? Pawn->GetCurrentWeapon() : nullptr;
		auto Item = Weapon ? Inventory->FindItemInstance(Weapon->GetItemEntryGuid()) : nullptr;
		auto Definition = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

		if (!Definition || ((UObject*)Definition)->GetName().find("HealSpray") == std::string::npos)
			return;

		auto& Spray = Sprays[PlayerController];
		int Ammo = Weapon->GetAmmoCount();

		if (Spray.Guid != Item->GetItemEntry()->GetItemGuid())
		{
			Spray = FSpray();
			Spray.Guid = Item->GetItemEntry()->GetItemGuid();
		}

		if (Ammo != Spray.Ammo && Logged++ < 100)
			LOG_INFO(LogDev, "Inventory: {} has {} left (its item says {}).", ((UObject*)Definition)->GetName(), Ammo, Item->GetItemEntry()->GetLoadedAmmo());

		Spray.Ammo = Ammo;
		Spray.bWasFull |= Ammo > 0;
		Spray.EmptyLooks = Ammo <= 0 ? Spray.EmptyLooks + 1 : 0;

		if (!Spray.bWasFull || Spray.EmptyLooks < 2) // Only one that we saw running out.
			return;

		auto Guid = Spray.Guid;
		LOG_INFO(LogDev, "Inventory: {} is empty, removing it.", ((UObject*)Definition)->GetName());
		Sprays.erase(PlayerController);
		Remove(PlayerController, Inventory, Guid, true);
	}

	inline void Tick()
	{
		static ULONGLONG NextCheck = 0;
		static std::map<UObject*, ULONGLONG> LastNeeded; // player -> when the empty item was last of use
		auto Time = GetTickCount64();

		if (Fortnite_Version < 26 || Time < NextCheck)
			return;

		NextCheck = Time + 1000;
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto PlayerController = (AFortPlayerControllerAthena*)Controllers.at(i);
			auto Inventory = PlayerController ? PlayerController->GetWorldInventory() : nullptr;

			if (!Inventory)
				continue;

			WatchSpray(PlayerController, Inventory);

			auto& Items = Inventory->GetItemList().GetItemInstances();
			bool bHasEmpty = false;
			FGuid Guid{};

			for (int k = 0; k < Items.Num() && !bHasEmpty; ++k)
			{
				auto Entry = Items.at(k) ? Items.at(k)->GetItemEntry() : nullptr;

				if (Entry && Entry->GetCount() == 0 && IsRemoteExplosive(Entry->GetItemDefinition()))
				{
					bHasEmpty = true;
					Guid = Entry->GetItemGuid();
				}
			}

			if (!bHasEmpty)
			{
				LastNeeded.erase(PlayerController);
				continue;
			}

			auto Needed = LastNeeded.try_emplace(PlayerController, Time).first;

			if (IsAnyExplosivePlaced())
				Needed->second = Time;

			if (Time - Needed->second < 5000) // The last one may still be in the air.
				continue;

			auto Pawn = PlayerController->GetMyFortPawn();
			auto Weapon = Pawn ? Pawn->GetCurrentWeapon() : nullptr;
			bool bInHand = Weapon && Weapon->GetItemEntryGuid() == Guid;

			LOG_INFO(LogDev, "Inventory: no remote explosives left, removing the empty item{}.", bInHand ? " from the player's hand" : "");

			Remove(PlayerController, Inventory, Guid, bInHand);
			LastNeeded.erase(PlayerController);
		}

		Controllers.Free();
	}
}
