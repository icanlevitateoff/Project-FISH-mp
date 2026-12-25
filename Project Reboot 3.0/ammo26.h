#pragma once

// 26.30: how much ammo comes with a weapon. The game has a table for that (amount per kind of ammo, times a factor for the weapon and
// one for the source); the old DropCount of the ammo isn't used any more and is far too low. Let the game's own function work it out.

#include "reboot.h"
#include "DataTableFunctionLibrary.h"
#include "finder.h"
#include "FortItem.h"
#include "FortWeaponItemDefinition.h"
#include "UObjectArray.h"
#include "SoftObjectPtr.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <vector>

namespace Ammo26
{
	inline bool IsSupported()
	{
		static bool bSupported = std::abs(Fortnite_Version - 26.30) < 0.001;
		return bSupported;
	}

	// The FortWeaponPickupSpawnAmmoData the game's settings point at.
	inline UObject* GetTable()
	{
		static UObject* Table = nullptr;
		static int Tries = 0;

		if (Table || Tries >= 5)
			return Table;

		++Tries;
		static auto TableClass = FindObject<UClass>("/Script/FortniteGame.FortWeaponPickupSpawnAmmoData");

		if (!TableClass)
			return nullptr;

		for (auto Path : { "/Game/Balance/DefaultGameDataBR.DefaultGameDataBR", "/Game/Balance/DefaultGameDataCommon.DefaultGameDataCommon", "/Game/Athena/Playlists/AthenaCompositeGameData.AthenaCompositeGameData" })
		{
			auto Settings = FindObject<UObject>(std::string(Path));

			for (auto Name : { "FortWeaponPickupSpawnAmmoData", "WeaponPickupSpawnAmmoData" })
			{
				int Offset = Settings && !Table ? Settings->GetOffset(Name, false) : -1;

				if (Offset != -1)
					Table = Settings->Get<TSoftObjectPtr<UObject>>(Offset).Get(TableClass, true);
			}
		}

		const char* How = "from the game's settings";

		for (int i = 0; !Table && ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (Object && Object->ClassPrivate == TableClass && !(Object->ObjectFlags & RF_ClassDefaultObject))
			{
				Table = Object;
				How = "found in memory";
			}
		}

		if (Table)
			Table->AddToRoot();

		LOG_INFO(LogDev, "Ammo: the table for weapons' ammo is {} ({}).", Table ? Table->GetFullName() : "missing", Table ? How : "using the old amounts");
		return Table;
	}

	constexpr int DefaultOffset = 0x40, WeaponsOffset = 0x68, SourcesOffset = 0x78; // of the table; the lists' entries are 0x30 bytes: tag, factor at 8

	struct FSource
	{
		uint32 Tag;
		std::string Name;
		float Factor;
	};

	// The factors for where a weapon comes from.
	inline const std::vector<FSource>& GetSources(UObject* Table)
	{
		static std::vector<FSource> Sources;
		static bool bRead = false;

		if (bRead)
			return Sources;

		bRead = true;
		std::string Text;

		for (int Offset : { SourcesOffset, WeaponsOffset })
		{
			auto& List = Table->Get<TArray<uint8>>(Offset);

			for (int i = 0; List.Data && i < List.Num() && i < 64; ++i)
			{
				auto Entry = List.Data + (size_t)i * 0x30;
				FName Tag{};
				memcpy(&Tag, Entry, 4); // names are 4 bytes in this exe
				FSource Source{ *(uint32*)Entry, Tag.ToString(), UDataTableFunctionLibrary::EvaluateScalableFloat(Entry + 8) };
				Text += std::format(" {}{} x{:.2f}", Offset == WeaponsOffset ? "weapon " : "", Source.Name, Source.Factor);

				if (Offset == SourcesOffset)
					Sources.push_back(Source);
			}
		}

		LOG_INFO(LogDev, "Ammo: factors: default x{:.2f}{}.", UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)Table + DefaultOffset), Text);
		return Sources;
	}

	inline std::string LootGroup; // what is being rolled right now (PickLootDrops)

	// The tag for a loot group, or 0 when the table has none that sounds like it.
	inline uint32 GetSourceTag(UObject* Table)
	{
		const char* Kind = LootGroup.find("FloorLoot") != std::string::npos ? "Floor" : LootGroup.find("Treasure") != std::string::npos ? "Chest" : nullptr;

		for (auto& Source : GetSources(Table))
		{
			if (Kind && Source.Name.find(Kind) != std::string::npos)
				return Source.Tag;
		}

		return 0;
	}

	struct FAsk
	{
		UObject *Table, *World, *Ammo;
		void *WeaponTags, *SourceTags;
		FFortItemEntry* Entry;
	};

	inline void(__fastcall* Calculate)(UObject*, UObject*, UObject*, void*, void*, FFortItemEntry*) = nullptr;

	inline bool Run(const FAsk* Ask)
	{
		__try
		{
			Calculate(Ask->Table, Ask->World, Ask->Ammo, Ask->WeaponTags, Ask->SourceTags, Ask->Entry);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// SourceTags is a gameplay tag container, or null.
	inline int GetCount(UFortWeaponItemDefinition* Weapon, UFortWorldItemDefinition* Ammo, void* SourceTags = nullptr)
	{
		static bool bBroken = false;
		static std::map<std::string, int> Logged;
		uint8 NoTags[0x20] = {};
		Calculate = decltype(Calculate)(RvaOnBuild(26.30, 0x82BA144));
		int Old = (std::max)(Ammo->GetDropCount(), 1);
		auto Table = IsSupported() && !bBroken && Calculate ? GetTable() : nullptr;
		int TagsOffset = Table ? ((UObject*)Weapon)->GetOffset("GameplayTags", false) : -1;

		if (!Table)
			return Old;

		static auto Entry = FFortItemEntry::MakeItemEntry(Ammo, 1); // only its count gets written, so one is enough
		static uint32 SourceTag;
		uint8 Source[0x20] = {}; // a tag container

		if (SourceTag = GetSourceTag(Table); SourceTag && !SourceTags)
		{
			auto& List = *(TArray<uint32>*)Source;
			List.Data = &SourceTag;
			List.ArrayNum = List.ArrayMax = 1;
			SourceTags = Source;
		}

		FAsk Ask{ Table, (UObject*)GetWorld(), (UObject*)Ammo, TagsOffset != -1 ? (uint8*)Weapon + TagsOffset : NoTags, SourceTags ? SourceTags : NoTags, Entry };

		if (!Run(&Ask))
		{
			bBroken = true;
			LOG_ERROR(LogDev, "Ammo: working out the amount crashed, using the old amounts.");
			return Old;
		}

		int Count = Entry->GetCount();

		if (Logged.size() < 60 && Logged.try_emplace(((UObject*)Weapon)->GetName(), Count).second)
			LOG_INFO(LogDev, "Ammo: {} comes with {} of {} from {} (it was {}).", ((UObject*)Weapon)->GetName(), Count, ((UObject*)Ammo)->GetName(), LootGroup, Old);

		return Count > 0 && Count <= 999 ? Count : Old;
	}
}
