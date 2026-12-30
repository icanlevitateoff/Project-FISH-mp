#include "FortItem.h"

#include "FortWeaponItemDefinition.h"
#include "AbilitySystemComponent.h"
#include "weaponmods28.h"

void FFortItemEntry::CopyModsFrom(FFortItemEntry* OtherItemEntry)
{
	WeaponMods28::Copy(this, OtherItemEntry);
}

void FFortItemEntry::SetStateValue(EFortItemEntryState StateType, int IntValue)
{
	for (int i = 0; i < GetStateValues().Num(); i++)
	{
		auto& State = GetStateValues().at(i, FFortItemEntryStateValue::GetStructSize());

		if (State.GetStateType() == StateType)
		{
			State.GetIntValue() = IntValue;
			return;
		}
	}

	auto idx = GetStateValues().AddUninitialized2(FFortItemEntryStateValue::GetStructSize()); // AddUninitialized?

	GetStateValues().AtPtr(idx, FFortItemEntryStateValue::GetStructSize())->GetIntValue() = IntValue;
	GetStateValues().AtPtr(idx, FFortItemEntryStateValue::GetStructSize())->GetStateType() = StateType;
	GetStateValues().AtPtr(idx, FFortItemEntryStateValue::GetStructSize())->GetNameValue() = FName(0);

	// idk some parentinventory stuff here

	// ItemEntry->bIsDirty = true;
}

FFortItemEntry* FFortItemEntry::MakeItemEntry(UFortItemDefinition* ItemDefinition, int Count, int LoadedAmmo, float Durability, int Level)
{
	auto Entry = Alloc<FFortItemEntry>(GetStructSize(), bUseFMemoryRealloc);

	if (!Entry)
		return nullptr;

	if (LoadedAmmo == -1)
	{
		if (auto WeaponDef = Cast<UFortWeaponItemDefinition>(ItemDefinition)) // bPreventDefaultPreload ?
			LoadedAmmo = WeaponDef->GetClipSize();
		else
			LoadedAmmo = 0;
	}

	Entry->MostRecentArrayReplicationKey = -1; // idk if we need to set this
	Entry->ReplicationID = -1;
	Entry->ReplicationKey = -1;

	Entry->GetItemDefinition() = ItemDefinition;
	Entry->GetCount() = Count;
	Entry->GetLoadedAmmo() = LoadedAmmo;
	Entry->GetDurability() = Durability;
	Entry->GetGameplayAbilitySpecHandle() = FGameplayAbilitySpecHandle(-1);
	Entry->GetParentInventory().ObjectIndex = -1;
	// 26.x: two stacks only go together if their level is the same, and the player's game says "you have too much" otherwise.
	// Loot, dropped items and capture points each came with another one, so everything that stacks gets the same.
	if (HasNewLoot() && Level != 0 && ItemDefinition && !Cast<UFortWeaponItemDefinition>(ItemDefinition) && ItemDefinition->GetMaxStackSize() > 1)
		Level = 0;

	Entry->GetLevel() = Level;
	// We want to add StateValues.Add(DurabilityInitialized); orwnatefc erwgearf yk
	// CoCreateGuid((GUID*)&Entry->GetItemGuid());
	// Entry->DoesUpdateStatsOnCollection() = true; // I think fortnite does this?

	WeaponMods28::Roll(Entry);

	return Entry;
}

void UFortItem::SetOwningControllerForTemporaryItem(UObject* Controller)
{
	static auto SOCFTIFn = FindObject<UFunction>(L"/Script/FortniteGame.FortItem.SetOwningControllerForTemporaryItem");
	this->ProcessEvent(SOCFTIFn, &Controller);
}