#pragma once

// 26.x: throwing the last remote explosive leaves an empty item in the slot, because the detonator is on the same item
// (AFortInventory::RemoveItem keeps it). Nothing in the game takes it away after the detonation, so do that here once none
// of the explosives are left.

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
			bool bUpdate = false;

			LOG_INFO(LogDev, "Inventory: no remote explosives left, removing the empty item{}.", bInHand ? " from the player's hand" : "");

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

			LastNeeded.erase(PlayerController);
		}

		Controllers.Free();
	}
}
