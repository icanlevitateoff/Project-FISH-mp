#pragma once

// 26.30 client: the "x 8" next to an ammo pickup never showed. The game's screens wait for an event that
// nothing sets off for ammo from our server. So watch the ammo in the inventory, and tell those screens when
// some was added.

#include "reboot.h"
#include "selftest.h"
#include "Class.h"
#include "Object.h"
#include "UObjectArray.h"
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Toast26
{
	struct FItemArray { UObject** Data; int Num; int Max; };

	inline ULONGLONG LastByGame = 0;
	inline int GameShown = 0;
	inline bool bTelling = false;

	// Did the game do it by itself after all?
	inline void WatchEvents(UObject* Object, UFunction* Function)
	{
		static auto StreamFn = FindObject<UFunction>(L"/Script/FortniteUI.PickupStream.HandleItemPickedUp");
		static auto FeedFn = FindObject<UFunction>(L"/Script/FortniteUI.FortResourceFeed.HandleItemPickedUp");

		if (bTelling || !Function || Function != StreamFn && Function != FeedFn)
			return;

		LastByGame = GetTickCount64();

		if (GameShown++ < 10)
			LOG_INFO(LogInit, "[Pickup] the game told {} of a pickup.", Object ? Object->GetName() : "nobody");
	}

	// The two widgets that show pickups. The delegate they listen to is on an object we couldn't get hold of (6183ada: "told 0
	// screens"), so go to them directly.
	inline std::vector<UObject*> GetScreens()
	{
		struct FScreen { UObject* Object; int Index; };
		static std::vector<FScreen> Screens;
		static ULONGLONG Next = 0;

		std::erase_if(Screens, [](const FScreen& Screen) { return GetObjectByIndex(Screen.Index) != Screen.Object; });

		// Both are made again for each match, sometimes one after the other.
		if (Screens.size() < 2 && GetTickCount64() >= Next)
		{
			Next = GetTickCount64() + 10000;
			Screens.clear();
			std::unordered_map<UObject*, bool> Classes;
			int Count = ChunkedObjects ? ChunkedObjects->Num() : 0;

			for (int i = 0; i < Count; ++i)
			{
				auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

				if (!Object || !Object->ClassPrivate)
					continue;

				auto [Known, bNew] = Classes.try_emplace((UObject*)Object->ClassPrivate, false);

				if (bNew)
				{
					for (UStruct* Class = Object->ClassPrivate; Class && !Known->second; Class = Class->GetSuperStruct())
					{
						auto Name = ((UObject*)Class)->GetName();
						Known->second = Name == "PickupStream" || Name == "FortResourceFeed";
					}
				}

				// Not the defaults, and not the templates inside other widgets' blueprints.
				if (Known->second && Object->GetPathName().starts_with("/Engine/Transient"))
					Screens.push_back({ Object, Object->InternalIndex });
			}

			static int Logged = 0;

			if (Logged++ < 10)
				LOG_INFO(LogInit, "[Pickup] found {} screens among {} objects.", Screens.size(), Count);
		}

		std::vector<UObject*> Result;

		for (auto& Screen : Screens)
			Result.push_back(Screen.Object);

		return Result;
	}

	inline void Tell(UObject* Item, int Added)
	{
		int Told = 0;
		std::string Names;
		bTelling = true;

		for (auto Screen : GetScreens())
		{
			auto Function = Screen->FindFunction("HandleItemPickedUp");

			if (!Function || Function->GetPropertiesSize() != 0x10)
				continue;

			struct { UObject* Item; int Count; int Pad; } Parameters{ Item, Added, 0 };
			Screen->ProcessEvent(Function, &Parameters);
			++Told;
			Names += " " + Screen->GetName();
		}

		bTelling = false;
		static int Logged = 0;

		if (Logged++ < 20)
			LOG_INFO(LogInit, "[Pickup] {} more of {}, told {} screens:{}", Added, Item->GetName(), Told, Names.empty() ? " none" : Names);
	}

	// Ten times a second, with the player's own controller.
	inline void Tick(UObject* Controller)
	{
		if (std::abs(Fortnite_Version - 26.30) > 0.001 || !Controller)
			return;

		static int InventoryOffset = Controller->GetOffset("WorldInventory", false);
		auto Inventory = InventoryOffset != -1 ? Controller->Get<UObject*>(InventoryOffset) : nullptr;

		if (!SelfTest::IsLive(Inventory))
			return;

		static int ListOffset = Inventory->GetOffset("Inventory", false);
		static int ItemsOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ItemInstances", false);
		static int DefinitionOffset = FindOffsetStruct("/Script/FortniteGame.FortItemEntry", "ItemDefinition", false);
		static int CountOffset = FindOffsetStruct("/Script/FortniteGame.FortItemEntry", "Count", false);
		static auto AmmoClass = FindObject<UClass>(L"/Script/FortniteGame.FortAmmoItemDefinition");
		static UObject* LastInventory = nullptr;
		static std::map<UObject*, int> Counts; // by item definition

		if (ListOffset == -1 || ItemsOffset == -1 || DefinitionOffset == -1 || CountOffset == -1 || !AmmoClass)
			return;

		bool bFirst = Inventory != LastInventory; // what is there from the start wasn't picked up
		LastInventory = Inventory;
		auto Items = *(FItemArray*)((uint8*)Inventory + ListOffset + ItemsOffset);
		std::map<UObject*, int> Now;

		for (int i = 0; Items.Data && i < Items.Num && i < 200; ++i)
		{
			auto Item = Items.Data[i];

			if (!SelfTest::IsLive(Item))
				continue;

			static int EntryOffset = Item->GetOffset("ItemEntry", false);

			if (EntryOffset == -1)
				return;

			auto Definition = *(UObject**)((uint8*)Item + EntryOffset + DefinitionOffset);
			int Count = *(int*)((uint8*)Item + EntryOffset + CountOffset);

			if (!Definition || !Definition->IsA(AmmoClass))
				continue;

			Now[Definition] += Count;
			auto Before = Counts.find(Definition);
			int Added = Now[Definition] - (Before != Counts.end() ? Before->second : 0);

			if (!bFirst && Added > 0 && GetTickCount64() - LastByGame > 500)
				Tell(Item, Added);
		}

		Counts = Now;
	}
}
