#pragma once

// 27.11 (Season OG): the vending machines of Chapter 1 are back, with one item for each kind of material. Ours were filled once at the
// start of a match, which doesn't work here: each machine is loaded with its piece of map. So fill them as they turn up. ("Old vending:"
// lines) They cost materials (the prices are FISH's, 27 December, and the ones of 5.20) and work once. 27.00 brought back the "classic"
// machines, so each rarity comes as often as in 5.20 (Fortnite wiki), and 26.66% of the spots have none (FISH).

#include "reboot.h"
#include "vending26.h"
#include "vendingmachine.h"
#include "fishbots.h"
#include "net26.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>

namespace OldVending27
{
	constexpr int Prices[] = { 75, 150, 225, 300, 375 }; // common to legendary

	// What each spot got, since its machine is loaded anew each time that part of the map comes back. -1: none, or sold.
	inline std::map<std::array<int, 3>, int> Spots;

	inline std::array<int, 3> GetSpot(AActor* Machine)
	{
		auto At = Machine->GetActorLocation();
		return { (int)std::lround((double)At.X / 50), (int)std::lround((double)At.Y / 50), (int)std::lround((double)At.Z / 50) };
	}

	inline int RollTier()
	{
		if (std::rand() % 10000 < 2666)
			return -1;

		int Roll = std::rand() % 100;
		return Roll < 9 ? 0 : Roll < 36 ? 1 : Roll < 63 ? 2 : Roll < 89 ? 3 : 4; // common to legendary
	}

	inline bool IsMachine(AActor* Actor)
	{
		static bool bOn = std::abs(Fortnite_Version - 27.11) < 0.001;
		static auto CollectorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingItemCollectorActor");
		return bOn && Actor && CollectorClass && Actor->IsA(CollectorClass) && ((UObject*)Actor->ClassPrivate)->GetName().find("VendingMachine") != std::string::npos;
	}

	inline TArray<FCollectorUnitInfo>* GetSlots(AActor* Machine)
	{
		static int Offset = Machine->GetOffset("ItemCollections", false);
		return Offset != -1 ? Machine->GetPtr<TArray<FCollectorUnitInfo>>(Offset) : nullptr;
	}

	inline int CountFilled(AActor* Machine)
	{
		auto Slots = GetSlots(Machine);
		int Count = 0;

		for (int i = 0; Slots && i < Slots->Num(); ++i)
			Count += Slots->AtPtr(i, FCollectorUnitInfo::GetPropertiesSize())->GetOutputItem() != nullptr;

		return Count;
	}

	inline void Fill(AActor* Machine)
	{
		static FLogBudget Budget{ 40 };
		auto Slots = GetSlots(Machine);
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!Slots || !GameState)
			return;

		// The machine's own loot group. Names are 4 bytes in this exe.
		static int GroupOffset = Machine->GetOffset("DefaultItemLootTierGroupName", false);
		FName Group{};

		if (GroupOffset != -1)
			memcpy(&Group, (uint8*)Machine + GroupOffset, 4);

		if (Group.ComparisonIndex.Value <= 0)
			Group = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaVending");

		auto [Known, bNew] = Spots.try_emplace(GetSpot(Machine), 0);

		if (bNew)
			Known->second = RollTier();

		int Tier = Known->second;
		Net26::EnsureAuthority(Machine);

		if (Tier == -1)
		{
			if (Budget.Take())
				LOG_INFO(LogDev, "Old vending: {} goes away, {}.", Machine->GetName(), bNew ? "this spot has none" : "it had none or was sold");

			Machine->K2_DestroyActor();
			return;
		}

		FillItemCollector((ABuildingItemCollectorActor*)Machine, Group, true, Tier);
		int Own = CountFilled(Machine);

		// Nothing for that group: guns from the chests instead.
		for (int i = 0; i < Slots->Num(); ++i)
		{
			auto Slot = Slots->AtPtr(i, FCollectorUnitInfo::GetPropertiesSize());

			if (Slot->GetOutputItem())
				continue;

			auto Drops = Vending26::Pick({}, GameState->GetWorldLevel());

			if (Drops.empty())
				continue;

			Slot->GetOutputItem() = (UFortWorldItemDefinition*)Drops[0]->GetItemDefinition();

			for (auto& Drop : Drops)
				Slot->GetOutputItemEntry()->AddPtr(Drop.ItemEntry, FFortItemEntry::GetStructSize());
		}

		std::string Names;

		for (int i = 0; i < Slots->Num(); ++i)
		{
			auto Slot = Slots->AtPtr(i, FCollectorUnitInfo::GetPropertiesSize());

			static UFortWorldItemDefinition* Materials[3] = { FindObject<UFortWorldItemDefinition>(L"/Game/Items/ResourcePickups/WoodItemData.WoodItemData"),
				FindObject<UFortWorldItemDefinition>(L"/Game/Items/ResourcePickups/StoneItemData.StoneItemData"), FindObject<UFortWorldItemDefinition>(L"/Game/Items/ResourcePickups/MetalItemData.MetalItemData") };

			if (!Slot->GetInputItem() && i < 3)
				Slot->GetInputItem() = Materials[i];

			Slot->GetInputCount()->GetValue() = (float)Prices[Tier]; // its table is empty, so the game uses the number as it is

			if (auto Item = (UObject*)Slot->GetOutputItem())
			{
				Item->AddToRoot(); // so it's still loaded when somebody buys it
				Names += " " + Item->GetName();
			}
		}

		if (int GoalOffset = Machine->GetOffset("OverrideGoal", false); GoalOffset != -1)
			Machine->Get<int>(GoalOffset) = Prices[Tier];

		Net26::WakeForReplication(Machine, "vending machine filled");

		if (Budget.Take())
			LOG_INFO(LogDev, "Old vending: filled {} from {} with rarity {} for {}, {} of {} slots from its own loot:{}.", Machine->GetName(), Group.ToString(), Tier, Prices[Tier], Own, Slots->Num(), Names);
	}

	inline void TickUnguarded()
	{
		static std::unordered_map<AActor*, int> Done; // and their places in the list of all objects, as addresses get used again
		static auto CollectorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingItemCollectorActor");

		if (!CollectorClass || UsedLootTierTables.empty())
			return;

		auto Machines = UGameplayStatics::GetAllActorsOfClass(GetWorld(), CollectorClass);

		for (int i = 0; i < Machines.Num(); ++i)
		{
			auto Machine = Machines.at(i);

			if (!IsMachine(Machine) || Machine->IsActorBeingDestroyed())
				continue;

			auto [Found, bFirst] = Done.try_emplace(Machine, Machine->InternalIndex);

			if (!bFirst && Found->second == Machine->InternalIndex)
				continue;

			Found->second = Machine->InternalIndex;
			Fill(Machine);
		}

		Machines.Free();
	}

	inline void Tick()
	{
		static bool bOff = std::abs(Fortnite_Version - 27.11) > 0.001 || std::string(GetCommandLineA()).find("-novending") != std::string::npos;
		static ULONGLONG Next = 0;
		void* Address = nullptr;

		if (bOff || !Globals::bFillVendingMachines || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 2000;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Old vending: caught a crash at exe+0x{:x}, so they stay empty this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}

	// True if this was one of these machines.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		if (!IsMachine(Machine))
			return false;

		auto Slots = GetSlots(Machine);
		static int ActiveOffset = Machine->GetOffset("ActiveInputItem", false);
		auto Active = ActiveOffset != -1 ? Machine->Get<UObject*>(ActiveOffset) : nullptr;
		FCollectorUnitInfo* Chosen = nullptr;

		// The one on display, or else the first that has something.
		for (int i = 0; Slots && i < Slots->Num(); ++i)
		{
			auto Slot = Slots->AtPtr(i, FCollectorUnitInfo::GetPropertiesSize());

			if (Slot->GetOutputItem() && (!Chosen || Active && (UObject*)Slot->GetInputItem() == Active))
				Chosen = Slot;
		}

		LOG_INFO(LogInteraction, "Old vending: {} used {}, on display {}, gives {}.", Controller->GetName(), Machine->GetName(), Active ? Active->GetName() : "nothing",
			Chosen ? ((UObject*)Chosen->GetOutputItem())->GetName() : "nothing");

		if (!Chosen)
			return true;

		// Pay first.
		auto Material = Chosen->GetInputItem();
		int Price = (int)Chosen->GetInputCount()->GetValue();
		auto Inventory = Controller->GetWorldInventory();

		if (Material && Price > 0 && !Controller->DoesBuildFree())
		{
			auto Item = Inventory ? Inventory->FindItemInstance(Material) : nullptr;
			int Has = Item ? Item->GetItemEntry()->GetCount() : 0;
			bool bShouldUpdate = false;

			if (Has < Price || !Inventory->RemoveItem(Item->GetItemEntry()->GetItemGuid(), &bShouldUpdate, Price, true))
			{
				LOG_INFO(LogInteraction, "Old vending: {} has {} of {}, it costs {}.", Controller->GetName(), Has, ((UObject*)Material)->GetName(), Price);
				return true;
			}

			if (bShouldUpdate)
				Inventory->Update();
		}

		auto Pawn = Controller->GetMyFortPawn();
		auto At = Pawn ? Pawn->GetActorLocation() : Machine->GetActorLocation();
		auto Entries = Chosen->GetOutputItemEntry();

		for (int i = 0; i < Entries->Num(); ++i)
		{
			auto Entry = Entries->AtPtr(i, FFortItemEntry::GetStructSize());

			PickupCreateData Data;
			Data.ItemEntry = FFortItemEntry::MakeItemEntry(Entry->GetItemDefinition(), Entry->GetCount(), Entry->GetLoadedAmmo(), MAX_DURABILITY, Entry->GetLevel());
			Data.SpawnLocation = At;
			Data.bToss = true;
			Data.bRandomRotation = true;
			Data.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
			Data.bShouldFreeItemEntryWhenDeconstructed = true;
			AFortPickup::SpawnPickup(Data);
		}

		Spots[GetSpot(Machine)] = -1;

		if (auto VendDeath = Machine->FindFunction("DoVendDeath"))
			Machine->ProcessEvent(VendDeath); // its way of going away

		Machine->K2_DestroyActor();
		return true;
	}
}
