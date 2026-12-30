#pragma once

// 28.00: weapon mod benches. The exe still opens the bench's menu, checks the distance and checks what a player can afford, but the
// part that takes the gold bars and puts the mod on the weapon (or takes it off) was left out. That is done here, right when the
// player's game asks for it. Log lines start with "Mod bench:". (-nomodbench turns it off.)

#include "reboot.h"
#include "abilitytrace26.h"
#include "mending26.h"
#include "weaponmods28.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortWeapon.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace ModBench28
{
	constexpr const char* PartPath = "/Script/WeaponModStation.FortWeaponModStationComponent";
	constexpr int UsualPrice = 75; // what guides give for Chapter 5 Season 1

	inline bool IsOn()
	{
		static bool bOn = Is2800() && WeaponMods28::IsOn() && std::string(GetCommandLineA()).find("-nomodbench") == std::string::npos;
		return bOn;
	}

	inline UObject* GetPart(AFortPlayerControllerAthena* Controller)
	{
		static UClass* Class = nullptr;

		if (!Class)
			Class = FindObject<UClass>(std::string(PartPath));

		return Class ? (UObject*)Controller->GetComponentByClass(Class) : nullptr;
	}

	inline UObject* GetOpenBench(UObject* Part)
	{
		int Offset = Part->GetOffset("CurrentInteractingWeaponModStation", false);
		return Offset != -1 ? Part->Get<UObject*>(Offset) : nullptr;
	}

	inline void OnPurchase(UObject* Part, void* Parameters, bool bRemove);

	// True if this was a mod bench, and it opened.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Bench)
	{
		if (!IsOn() || ((UObject*)Bench->ClassPrivate)->GetName().find("WeaponModStation") == std::string::npos)
			return false;

		static std::map<AActor*, ULONGLONG> LastUse; // one press can arrive more than once
		auto& Last = LastUse[Controller];

		if (GetTickCount64() - Last < 700)
			return true;

		Last = GetTickCount64();
		AbilityTrace26::OnModPurchase = OnPurchase;
		auto Part = GetPart(Controller);

		if (!Part)
		{
			LOG_WARN(LogInteraction, "Mod bench: {} has no part for it.", Controller->GetName());
			return false;
		}

		// The server's copy may think it's still open. The game does nothing then, so close it first.
		static auto Stop = (void(__fastcall*)(UObject*, AActor*))RvaOnBuild(28.00, 0xA85BDE4);
		static auto Start = (void(__fastcall*)(UObject*, AActor*))RvaOnBuild(28.00, 0xA85BE90);

		if (GetOpenBench(Part) == Bench)
			Stop(Part, Bench);

		Start(Part, Bench);

		if (GetOpenBench(Part) != Bench)
		{
			LOG_WARN(LogInteraction, "Mod bench: the game didn't open it for {}.", Controller->GetName());
			return false;
		}

		LOG_INFO(LogInteraction, "Mod bench: opened for {}, who has {} gold bars.", Controller->GetName(), Mending26::CountBars(Controller));
		return true;
	}

	inline uint32 GetSlotTag(UObject* Mod)
	{
		int Offset = Mod ? Mod->GetOffset("ModSlot", false) : -1;
		return Offset != -1 ? Mod->Get<uint32>(Offset) : 0;
	}

	// Puts these slots on the item, in both copies of it, and on the weapon that is in hand.
	inline void Apply(AFortInventory* Inventory, UFortItem* Item, AFortWeapon* Weapon, uint32 Tag, UObject* New)
	{
		auto Entry = Item->GetItemEntry();
		auto Slots = WeaponMods28::Read(WeaponMods28::GetSlots(Entry));
		Slots.erase(std::remove_if(Slots.begin(), Slots.end(), [&](auto& Slot) { return GetSlotTag(Slot.Mod) == Tag; }), Slots.end());

		if (New)
			Slots.push_back({ New, 1 });

		WeaponMods28::Set(Entry, Slots);
		Inventory->GetItemList().MarkItemDirty(Entry);

		if (auto Replicated = Inventory->FindReplicatedEntry(Entry->GetItemGuid()))
		{
			WeaponMods28::Set(Replicated, Slots);
			Inventory->GetItemList().MarkItemDirty(Replicated);
		}

		static auto Add = (bool(__fastcall*)(AFortWeapon*, WeaponMods28::FSlot*))RvaOnBuild(28.00, 0x9A0FCCC); // takes the place of the one in the same slot
		static auto RemoveAt = (void(__fastcall*)(AFortWeapon*, int))RvaOnBuild(28.00, 0x9A37E70);
		static constexpr int OnWeapon = 0xEE0; // the weapon's own list, the one both of these change

		if (New)
		{
			WeaponMods28::FSlot Slot{ New, 1 };

			if (!Add(Weapon, &Slot))
				LOG_WARN(LogInteraction, "Mod bench: the weapon in hand didn't take {}.", New->GetName());

			return;
		}

		auto List = WeaponMods28::Read(Weapon->Get<WeaponMods28::FList>(OnWeapon));

		for (int i = (int)List.size() - 1; i >= 0; --i)
		{
			if (GetSlotTag(List[i].Mod) == Tag)
				RemoveAt(Weapon, i);
		}
	}

	// What the weapon has in this slot when it comes without mods, like iron sights.
	inline UObject* GetOwnMod(UFortItem* Item, uint32 Tag)
	{
		auto Definition = (UObject*)Item->GetItemEntry()->GetItemDefinition();
		int Offset = Definition ? Definition->GetOffset("WeaponModSlots", false) : -1;

		if (Offset != -1)
		{
			for (auto& Slot : WeaponMods28::Read(Definition->Get<WeaponMods28::FList>(Offset)))
			{
				if (Slot.Mod && GetSlotTag(Slot.Mod) == Tag)
					return Slot.Mod;
			}
		}

		return nullptr;
	}

	// The player's game wants to buy or remove a mod. The game's own function runs after this, and only checks.
	inline void OnPurchase(UObject* Part, void* Parameters, bool bRemove)
	{
		static UClass* Class = nullptr;

		if (!Class)
			Class = FindObject<UClass>(std::string(PartPath));

		if (!IsOn() || !Class || !Part->IsA(Class))
			return;

		auto Controller = Cast<AFortPlayerControllerAthena>(((UActorComponent*)Part)->GetOwner());
		auto Mod = ((UObject**)Parameters)[0];
		auto Weapon = Cast<AFortWeapon>(((UObject**)Parameters)[1]);
		auto Inventory = Controller ? Controller->GetWorldInventory() : nullptr;
		auto Item = Weapon && Inventory ? Inventory->FindItemInstance(Weapon->GetItemEntryGuid()) : nullptr;
		uint32 Tag = GetSlotTag(Mod);
		const char* Doing = bRemove ? "remove" : "buy";

		if (!Item || !Tag || !GetOpenBench(Part))
		{
			LOG_WARN(LogInteraction, "Mod bench: can't {} {} (own weapon {}, slot {}, bench open {}).", Doing, Mod ? Mod->GetName() : "nothing", Item != nullptr, Tag, GetOpenBench(Part) != nullptr);
			return;
		}

		auto Slots = WeaponMods28::Read(WeaponMods28::GetSlots(Item->GetItemEntry()));
		bool bHasIt = std::any_of(Slots.begin(), Slots.end(), [&](auto& Slot) { return Slot.Mod == Mod; });
		auto Own = GetOwnMod(Item, Tag);

		// One press can arrive twice, and the second one has nothing left to do.
		if (bHasIt != bRemove || bRemove && Mod == Own)
		{
			LOG_INFO(LogInteraction, "Mod bench: nothing to do to {} {}, {} has it: {}.", Doing, Mod->GetName(), Weapon->GetName(), bHasIt);
			return;
		}

		static auto CanTake = (bool(__fastcall*)(AFortWeapon*, UObject*))RvaOnBuild(28.00, 0x9A163F4);
		static auto GetPrice = (float(__fastcall*)(UObject*, UObject*))RvaOnBuild(28.00, 0xA85A160);
		static auto GetNumber = (int(__fastcall*)(void*, float))RvaOnBuild(28.00, 0x3F919DC);

		if (!bRemove && !CanTake(Weapon, Mod))
		{
			LOG_WARN(LogInteraction, "Mod bench: {} doesn't fit on {}.", Mod->GetName(), Weapon->GetName());
			return;
		}

		int RemoveOffset = Part->GetOffset("RemoveModCost", false);
		int Price = !bRemove ? (int)GetPrice(Part, Mod) : RemoveOffset != -1 ? GetNumber((uint8*)Part + RemoveOffset, 0.f) : 0;

		if (!bRemove && Price <= 0)
		{
			LOG_WARN(LogInteraction, "Mod bench: the game has no price for {}, taking {}.", Mod->GetName(), UsualPrice);
			Price = UsualPrice;
		}

		if (Price > 0 && !Mending26::Pay(Controller, Price))
		{
			LOG_INFO(LogInteraction, "Mod bench: {} has {} gold bars, {} are needed.", Controller->GetName(), Mending26::CountBars(Controller), Price);
			return;
		}

		Apply(Inventory, Item, Weapon, Tag, bRemove ? Own : Mod);
		Inventory->Update();
		LOG_INFO(LogInteraction, "Mod bench: {} {} {} on {} for {} gold bars, {} left.", Controller->GetName(), bRemove ? "removed" : "bought", Mod->GetName(), Weapon->GetName(), Price, Mending26::CountBars(Controller));
	}
}
