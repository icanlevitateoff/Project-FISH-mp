#pragma once

// 28.00: the mods that weapons come with. The game keeps them in the item's own entry (WeaponModSlots) and puts them on the weapon when
// it's equipped, but the part that picks them is left out of this exe. What to pick from is there: a table with sets of mods per kind of
// weapon, and each set has a list of mods per rarity.

#include "reboot.h"
#include "FortItem.h"
#include "FortItemDefinition.h"
#include "DataTable.h"
#include <algorithm>
#include <combaseapi.h>
#include <cstdlib>
#include <string>
#include <vector>

namespace WeaponMods28
{
	struct FSlot { UObject* Mod; uint8 bDynamic, Pad[7]; };
	struct FList { uint8* Data; int Num, Max; };

	static_assert(sizeof(FSlot) == 0x10);

	inline int GetSlotsOffset()
	{
		static int Offset = [] {
			if (Fortnite_Version < 28 || Fortnite_Version >= 29)
				return -1;

			auto Slot = FindObject<UStruct>(L"/Script/FortniteGame.FortWeaponModSlot");
			int Found = Slot && Slot->GetPropertiesSize() == sizeof(FSlot) ? (int)FindOffsetStruct("/Script/FortniteGame.FortItemEntry", "WeaponModSlots", false) : -1;
			LOG_INFO(LogDev, "Weapon mods: {}.", Found != -1 ? "an item has room for them" : "NOT supported here");
			return Found;
		}();

		return Offset;
	}

	inline bool IsOn() { return GetSlotsOffset() != -1; }
	inline FList& GetSlots(FFortItemEntry* Entry) { return *(FList*)(__int64(Entry) + GetSlotsOffset()); }

	// Gives the entry a list of its own. Whatever it had is left alone, since another entry may share it.
	inline void Set(FFortItemEntry* Entry, const std::vector<FSlot>& Slots)
	{
		auto& List = GetSlots(Entry);
		List = {};

		if (Slots.empty())
			return;

		List.Data = AllocUnreal<uint8>(sizeof(FSlot) * Slots.size());
		memcpy(List.Data, Slots.data(), sizeof(FSlot) * Slots.size());
		List.Num = List.Max = (int)Slots.size();
	}

	inline std::vector<FSlot> Read(const FList& List)
	{
		if (!List.Data || List.Num <= 0 || List.Num > 32)
			return {};

		return std::vector<FSlot>((FSlot*)List.Data, (FSlot*)List.Data + List.Num);
	}

	inline void Copy(FFortItemEntry* To, FFortItemEntry* From)
	{
		if (IsOn() && To != From && GetSlots(From).Num > 0)
			Set(To, Read(GetSlots(From)));
	}

	// An entry that was copied byte for byte shares the other one's list. Give it its own.
	inline void Detach(FFortItemEntry* Entry)
	{
		if (Entry && IsOn())
			Set(Entry, Read(GetSlots(Entry)));
	}

	// Items for somebody without a player controller can come without a guid. The game finds an item by it, and so do we.
	inline void MakeGuid(FFortItemEntry* Entry)
	{
		if (!Entry || !IsOn() || Entry->GetItemGuid() != FGuid{})
			return;

		static bool bLogged = false;

		if (!bLogged)
			LOG_INFO(LogDev, "Weapon mods: the game gave {} no guid, so items get one from us.", Entry->GetItemDefinition() ? ((UObject*)Entry->GetItemDefinition())->GetName() : "an item");

		bLogged = true;
		static_cast<void>(CoCreateGuid((GUID*)&Entry->GetItemGuid()));
	}

	// The table with the sets, once the game has loaded it.
	inline UDataTable* GetTable()
	{
		static UObject* Data = nullptr;
		static int Index = -1;
		static ULONGLONG LastLook = 0;

		if (!Data || GetObjectByIndex(Index) != Data)
		{
			Data = nullptr;

			if (LastLook && GetTickCount64() - LastLook < 2000)
				return nullptr;

			LastLook = GetTickCount64();

			for (auto Object : GetAllObjectsOfClass(FindObject<UClass>(L"/Script/FortniteGame.FortWeaponPickupSpawnModData")))
			{
				int Offset = Object->GetOffset("ModSetDataTable", false);

				if (Offset != -1 && Object->Get<UDataTable*>(Offset))
				{
					Data = Object;
					Index = Object->InternalIndex;
				}
			}

			if (!Data)
				return nullptr;
		}

		return Data->Get<UDataTable*>(Data->GetOffset("ModSetDataTable"));
	}

	// One of the sets that are for this weapon, by their weights.
	inline UObject* PickSet(UObject* Weapon)
	{
		auto Table = GetTable();
		static const std::string Row = "/Script/FortniteGame.FortWeaponModSetRow";
		static int TagOffset = FindOffsetStruct(Row, "BucketTag", false), SetOffset = FindOffsetStruct(Row, "Set", false), WeightOffset = FindOffsetStruct(Row, "RandomWeight", false);
		int Tags = Weapon->GetOffset("GameplayTags", false);

		if (!Table || TagOffset == -1 || SetOffset == -1 || WeightOffset == -1 || Tags == -1)
			return nullptr;

		auto& Own = Weapon->Get<FList>(Tags); // names are 4 bytes here
		std::vector<std::pair<UObject*, float>> Fitting;
		float Sum = 0;

		for (auto& Pair : Table->GetRowMap())
		{
			auto Data = (uint8*)Pair.Second;
			auto ModSet = Data ? *(UObject**)(Data + SetOffset) : nullptr;
			uint32 Tag = Data ? *(uint32*)(Data + TagOffset) : 0;
			float Weight = Data ? *(float*)(Data + WeightOffset) : 0;

			if (!ModSet || !Tag || Weight <= 0)
				continue;

			for (int i = 0; Own.Data && i < Own.Num; ++i)
			{
				if (((uint32*)Own.Data)[i] == Tag)
				{
					Fitting.push_back({ ModSet, Weight });
					Sum += Weight;
					break;
				}
			}
		}

		if (Fitting.empty())
			return nullptr;

		float Roll = Sum * rand() / (RAND_MAX + 1.f);

		for (auto& [ModSet, Weight] : Fitting)
		{
			if ((Roll -= Weight) < 0)
				return ModSet;
		}

		return Fitting.back().first;
	}

	inline std::vector<UObject*> GetMods(UObject* ModSet, int Rarity)
	{
		static constexpr const char* Lists[] = { "CommonRarityMods", "UncommonRarityMods", "RareRarityMods", "EpicRarityMods", "LengdaryRarityMods" }; // the game's own spelling
		std::vector<UObject*> Mods;
		int Offset = Rarity >= 0 && Rarity < 5 ? ModSet->GetOffset(Lists[Rarity], false) : -1;

		if (Offset == -1)
			return Mods;

		auto& List = ModSet->Get<FList>(Offset);

		for (int i = 0; List.Data && i < List.Num && i < 16; ++i)
		{
			if (auto Mod = ((UObject**)List.Data)[i])
				Mods.push_back(Mod);
		}

		return Mods;
	}

	// The list of a weapon that was just made: what every weapon of its kind has (iron sights, magazine), and the mods of a set.
	inline void Roll(FFortItemEntry* Entry)
	{
		auto Weapon = Entry && IsOn() ? (UObject*)Entry->GetItemDefinition() : nullptr;
		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");

		if (!Weapon || !WeaponClass || !Weapon->IsA(WeaponClass))
			return;

		int Defaults = Weapon->GetOffset("WeaponModSlots", false), RarityOffset = Weapon->GetOffset("Rarity", false);
		auto Slots = Defaults != -1 ? Read(Weapon->Get<FList>(Defaults)) : std::vector<FSlot>();

		if (Slots.empty()) // not a weapon that takes mods
			return;

		int Rarity = RarityOffset != -1 ? Weapon->Get<uint8>(RarityOffset) : -1;
		auto ModSet = PickSet(Weapon);
		std::string Names;

		for (auto Mod : ModSet ? GetMods(ModSet, Rarity) : std::vector<UObject*>())
		{
			int SlotOffset = Mod->GetOffset("ModSlot", false);
			uint32 Tag = SlotOffset != -1 ? Mod->Get<uint32>(SlotOffset) : 0;
			Names += " " + Mod->GetName();

			// It takes the place of the weapon's own one.
			Slots.erase(std::remove_if(Slots.begin(), Slots.end(), [&](auto& Slot) { return Slot.Mod && SlotOffset != -1 && Slot.Mod->Get<uint32>(SlotOffset) == Tag; }), Slots.end());
			Slots.push_back({ Mod, 1 });
		}

		Set(Entry, Slots);
		static int Logged = 0;

		if (Logged++ < 60)
			LOG_INFO(LogDev, "Weapon mods: {} (rarity {}) got {}:{}.", Weapon->GetName(), Rarity, ModSet ? ModSet->GetName() : GetTable() ? "no set, none is for it" : "no set, the table isn't loaded", Names.empty() ? " nothing" : Names);
	}
}
