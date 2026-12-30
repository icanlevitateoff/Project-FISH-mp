#pragma once

#include "Actor.h"
#include "Class.h"

#include "NetSerialization.h"
#include "FortItem.h"
#include "FortItemDefinition.h"

#include "reboot.h"
#include <set>
#include <string>

#define REMOVE_ALL_ITEMS -1

// 26.x: things you carry outside of the five slots, such as the keys for locked chests. The item says so itself.
static bool IsOutsideOfSlots26(UFortItemDefinition* ItemDefinition)
{
	auto Object = (UObject*)ItemDefinition;
	static auto WorldItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortWorldItemDefinition");

	if (!WorldItemDefinitionClass || !Object->IsA(WorldItemDefinitionClass))
		return false;

	static int SlotsOffset = Object->GetOffset("NumberOfSlotsToTake", false);
	static int OverflowOffset = Object->GetOffset("bForceIntoOverflow", false);
	static auto OverflowMask = OverflowOffset != -1 ? GetFieldMask(Object->GetProperty("bForceIntoOverflow")) : 0;
	int Slots = SlotsOffset != -1 ? Object->Get<uint8>(SlotsOffset) : 1;
	bool bOverflow = OverflowOffset != -1 && Object->ReadBitfieldValue(OverflowOffset, OverflowMask);
	auto Name = Object->GetName();
	bool bOutside = Slots == 0 || bOverflow || Name.find("KeysAndLocks") != std::string::npos;
	static std::set<std::string> Logged;

	if (Logged.size() < 100 && Logged.insert(Name).second)
		LOG_INFO(LogDev, "Slots: {} takes {} slots, goes to the overflow {}: {}.", Name, Slots, bOverflow, bOutside ? "doesn't fill a slot" : "fills a slot");

	return bOutside;
}

// A blade, a lightsaber or a hammer is a melee weapon like the pickaxe, but it takes a slot. Counted as none, 24.40's Kinetic Blade
// became a sixth item, and the player's game then stopped swapping items (FISH, 27 December). Only the pickaxe can't be dropped.
static bool IsCarriedMeleeWeapon(UFortItemDefinition* ItemDefinition)
{
	auto Object = (UObject*)ItemDefinition;
	static auto MeleeClass = FindObject<UClass>("/Script/FortniteGame.FortWeaponMeleeItemDefinition");
	static auto EditToolClass = FindObject<UClass>("/Script/FortniteGame.FortEditToolItemDefinition");

	if (Fortnite_Version < 11 || !MeleeClass || !Object->IsA(MeleeClass) || EditToolClass && Object->IsA(EditToolClass))
		return false;

	static int DropOffset = Object->GetOffset("bCanBeDropped", false);

	if (DropOffset == -1 && Fortnite_Version >= 30)
		return ItemDefinition->LooksDroppable() && ItemDefinition->ReadPickupFlag("bCanBeDroppedFromInventory", true);

	static auto DropMask = DropOffset != -1 ? GetFieldMask(Object->GetProperty("bCanBeDropped")) : 0;
	return DropOffset != -1 && Object->ReadBitfieldValue(DropOffset, DropMask) && Object->GetName().find("Harvest") == std::string::npos;
}

static bool IsPrimaryQuickbar(UFortItemDefinition* ItemDefinition)
{
	if (IsCarriedMeleeWeapon(ItemDefinition))
		return !HasServerFixes() || !IsOutsideOfSlots26(ItemDefinition);

	/* if (ItemDefinition->IsA(UFortDecoItemDefinition::StaticClass()))
	{
		if (ItemDefinition->IsA(UFortTrapItemDefinition::StaticClass()))
			return false;
		else
			return true;
	}
	else if (ItemDefinition->IsA(UFortWeaponItemDefinition::StaticClass()))
		return true; */

	static auto FortWeaponMeleeItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortWeaponMeleeItemDefinition");
	static auto FortEditToolItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortEditToolItemDefinition");
	static auto FortBuildingItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortBuildingItemDefinition");
	static auto FortAmmoItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortAmmoItemDefinition");
	static auto FortResourceItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortResourceItemDefinition");
	static auto FortTrapItemDefinitionClass = FindObject<UClass>("/Script/FortniteGame.FortTrapItemDefinition");

	if (!ItemDefinition->IsA(FortWeaponMeleeItemDefinitionClass) && !ItemDefinition->IsA(FortEditToolItemDefinitionClass) &&
		!ItemDefinition->IsA(FortBuildingItemDefinitionClass) && !ItemDefinition->IsA(FortAmmoItemDefinitionClass)
		&& !ItemDefinition->IsA(FortResourceItemDefinitionClass) && !ItemDefinition->IsA(FortTrapItemDefinitionClass))
		return !HasServerFixes() || !IsOutsideOfSlots26(ItemDefinition);

	return false;
}

enum class EFortInventoryType : unsigned char
{
	World = 0,
	Account = 1,
	Outpost = 2,
	MAX = 3,
};

struct FItemGuidAndCount
{
public:
	int32                                        Count;                                             // 0x0(0x4)(Edit, BlueprintVisible, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
	struct FGuid                                 ItemGuid;                                          // 0x4(0x10)(Edit, BlueprintVisible, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
};

struct FFortItemList : public FFastArraySerializer
{
	TArray<UFortItem*>& GetItemInstances()
	{
		static auto ItemInstancesOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ItemInstances");
		return *(TArray<UFortItem*>*)(__int64(this) + ItemInstancesOffset);
	}

	TArray<FFortItemEntry>& GetReplicatedEntries()
	{
		static auto ReplicatedEntriesOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ReplicatedEntries");
		return *(TArray<FFortItemEntry>*)(__int64(this) + ReplicatedEntriesOffset);
	}
};

class AFortInventory : public AActor
{
public:
	FFortItemList& GetItemList()
	{
		static auto InventoryOffset = GetOffset("Inventory");
		return Get<FFortItemList>(InventoryOffset);
	}

	EFortInventoryType& GetInventoryType()
	{
		static auto InventoryOffset = GetOffset("InventoryType");
		return Get<EFortInventoryType>(InventoryOffset);
	}

	void HandleInventoryLocalUpdate()
	{
		static auto HandleInventoryLocalUpdateFn = FindObject<UFunction>(L"/Script/FortniteGame.FortInventory.HandleInventoryLocalUpdate");
		ProcessEvent(HandleInventoryLocalUpdateFn);
	}

	FORCENOINLINE void Update(bool bMarkArrayDirty = true)
	{
		HandleInventoryLocalUpdate();

		if (bMarkArrayDirty)
		{
			GetItemList().MarkArrayDirty();
		}
	}

	void KeepMods(const std::vector<UFortItem*>& Added, FFortItemEntry* From); // the mods of the weapon that was picked up, not new ones
	std::pair<std::vector<UFortItem*>, std::vector<UFortItem*>> AddItem(FFortItemEntry* ItemEntry, bool* bShouldUpdate, bool bShowItemToast = false, int OverrideCount = -1);
	std::pair<std::vector<UFortItem*>, std::vector<UFortItem*>> AddItem(UFortItemDefinition* ItemDefinition, bool* bShouldUpdate, int Count = 1, int LoadedAmmo = -1, bool bShowItemToast = false);
	// 26.x: sets the "you picked up N of these" state the client shows as a popup, on the item and its replicated copy.
	// Added 0 clears it, so that later count changes (firing) don't show it again. Mark both dirty afterwards.
	static void SetPickupToast(FFortItemEntry* Entry, FFortItemEntry* ReplicatedEntry, int Added);
	bool RemoveItem(const FGuid& ItemGuid, bool* bShouldUpdate, int Count, bool bForceRemoval = false, bool bIgnoreVariables = false);
	void SwapItem(const FGuid& ItemGuid, FFortItemEntry* NewItemEntry, int OverrideNewCount = -1, std::pair<FFortItemEntry*, FFortItemEntry*>* outEntries = nullptr);
	void ModifyCount(UFortItem* ItemInstance, int New, bool bRemove = false, std::pair<FFortItemEntry*, FFortItemEntry*>* outEntries = nullptr, bool bUpdate = true, bool bShowItemToast = false);
	
	UFortItem* GetPickaxeInstance();
	UFortItem* FindItemInstance(UFortItemDefinition* ItemDefinition);

	void CorrectLoadedAmmo(const FGuid& Guid, int NewAmmoCount);

	UFortItem* FindItemInstance(const FGuid& Guid);
	FFortItemEntry* FindReplicatedEntry(const FGuid& Guid);

	// static UClass* StaticClass();
};