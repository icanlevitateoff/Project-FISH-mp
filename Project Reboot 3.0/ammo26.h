#pragma once

// 26.30: how much ammo comes with a weapon. The game has a table for that (amount per kind of ammo, times a factor for the weapon and
// one for the source); the old DropCount of the ammo isn't used any more and is far too low. Let the game's own function work it out.

#include "reboot.h"
#include "finder.h"
#include "FortItem.h"
#include "FortWeaponItemDefinition.h"
#include "UObjectArray.h"
#include "SoftObjectPtr.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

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
		FAsk Ask{ Table, (UObject*)GetWorld(), (UObject*)Ammo, TagsOffset != -1 ? (uint8*)Weapon + TagsOffset : NoTags, SourceTags ? SourceTags : NoTags, Entry };

		if (!Run(&Ask))
		{
			bBroken = true;
			LOG_ERROR(LogDev, "Ammo: working out the amount crashed, using the old amounts.");
			return Old;
		}

		int Count = Entry->GetCount();

		if (Logged.size() < 60 && Logged.try_emplace(((UObject*)Weapon)->GetName(), Count).second)
			LOG_INFO(LogDev, "Ammo: {} comes with {} of {} (it was {}).", ((UObject*)Weapon)->GetName(), Count, ((UObject*)Ammo)->GetName(), Old);

		return Count > 0 && Count <= 999 ? Count : Old;
	}
}
