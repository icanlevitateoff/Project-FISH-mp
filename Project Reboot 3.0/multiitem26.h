#pragma once

// Some weapons are an item with several weapons inside, which it switches between (class FortWorldMultiItemDefinition, such as
// the EvoChrome guns of 22.40). The outer item is no weapon: equipping it does nothing without a word. The game asks the item in
// the inventory which of its weapons is the current one, and so do we.

#include "reboot.h"
#include "finder.h"
#include "FortItem.h"
#include "FortWeaponItemDefinition.h"

namespace MultiItem26
{
	// UFortWorldMultiItemDefinition::GetCurrentWeaponItemDefinition(this, item).
	using GetWeaponFn = UObject*(__fastcall*)(UObject* Definition, UObject* Item);

	// SEH-guarded. Nothing with a destructor may live in this frame.
	inline bool TryGetWeapon(GetWeaponFn Fn, UObject* Definition, UObject* Item, UObject** Out)
	{
		__try
		{
			*Out = Fn(Definition, Item);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline bool IsMultiItem(UObject* Definition)
	{
		static auto Class = HasServerFixes() ? FindObject<UClass>(L"/Script/FortniteGame.FortWorldMultiItemDefinition") : nullptr;
		return Class && Definition && Definition->IsA(Class);
	}

	// The weapon to equip for this item, or null if we can't tell.
	inline UFortItemDefinition* GetWeapon(UFortItem* Item, UFortItemDefinition* Definition)
	{
		static FLogBudget Budget{ 40 };
		static auto ItemClass = FindObject<UClass>(L"/Script/FortniteGame.FortWorldMultiItem");
		static auto Fn = (GetWeaponFn)(RvaOnBuild(22.40, 0x7EC9FC4) | RvaOnBuild(23.30, 0x8A004E8) | RvaOnBuild(24.40, 0x9F7BEC0)
			| RvaOnBuild(25.30, 0x9607AF4) | RvaOnBuild(26.30, 0x83CA844) | RvaOnBuild(27.11, 0x9BCE98C) | RvaOnBuild(28.00, 0x9096628) | RvaOnBuild(30.00, 0x9C06250));

		bool bRightClass = Item && ItemClass && Item->IsA(ItemClass), bRan = false;
		UObject* Weapon = nullptr;

		if (Fn && bRightClass)
			bRan = TryGetWeapon(Fn, Definition, Item, &Weapon);

		auto Result = bRan && Weapon ? Cast<UFortWeaponItemDefinition>(Weapon) : nullptr;

		if (Budget.Take())
		{
			LOG_INFO(LogDev, "Multi item: {} holds {} (item class {}, function {}).", ((UObject*)Definition)->GetName(), Result ? ((UObject*)Result)->GetName() : "nothing we can equip",
				Item ? ((UObject*)Item->ClassPrivate)->GetName() : "none", !Fn ? "not known" : !bRightClass ? "not asked" : bRan ? "ran" : "failed");
		}

		return Result;
	}
}
