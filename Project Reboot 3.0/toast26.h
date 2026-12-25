#pragma once

// 26.30 client: the "x 8" next to an ammo pickup never showed. The game's screens wait for OnItemPickedUp of the inventory
// context, and nothing sets it off for ammo from our server. So watch the ammo in the inventory, and tell those screens when
// some was added.

#include "reboot.h"
#include "Class.h"
#include "Object.h"
#include "UObjectArray.h"
#include <map>
#include <string>

namespace Toast26
{
	struct FItemArray { UObject** Data; int Num; int Max; };
	struct FBinding { int Index; int Serial; uint32 Function; }; // names are 4 bytes in this exe
	struct FBindings { FBinding* Data; int Num; int Max; };

	inline ULONGLONG LastByGame = 0;
	inline int GameShown = 0;

	// Did the game do it by itself after all?
	inline void WatchEvents(UObject* Object, UFunction* Function)
	{
		static auto StreamFn = FindObject<UFunction>(L"/Script/FortniteUI.PickupStream.HandleItemPickedUp");
		static auto FeedFn = FindObject<UFunction>(L"/Script/FortniteUI.FortResourceFeed.HandleItemPickedUp");

		if (!Function || Function != StreamFn && Function != FeedFn)
			return;

		LastByGame = GetTickCount64();

		if (GameShown++ < 10)
			LOG_INFO(LogInit, "[Pickup] the game told {} of a pickup.", Object ? Object->GetName() : "nobody");
	}

	inline UObject* GetContext()
	{
		static UObject* Context = nullptr;
		static int Index = -1;
		static ULONGLONG Next = 0;

		if (Context && GetObjectByIndex(Index) == Context)
			return Context;

		Context = nullptr;
		static auto ContextClass = FindObject<UClass>(L"/Script/FortniteUI.FortInventoryContext");

		if (!ContextClass || !ChunkedObjects || GetTickCount64() < Next)
			return nullptr;

		Next = GetTickCount64() + 10000;

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object || !Object->ClassPrivate || !Object->IsA(ContextClass) || Object->GetName().starts_with("Default__"))
				continue;

			Context = Object;
			Index = Object->InternalIndex;
			LOG_INFO(LogInit, "[Pickup] the inventory context is {}.", Object->GetName());
			break;
		}

		return Context;
	}

	inline void Tell(UObject* Item, int Added)
	{
		auto Context = GetContext();
		static int DelegateOffset = Context ? Context->GetOffset("OnItemPickedUp", false) : -1;
		int Told = 0;
		std::string Names;

		if (Context && DelegateOffset != -1)
		{
			auto Bindings = *(FBindings*)((uint8*)Context + DelegateOffset);

			for (int i = 0; Bindings.Data && i < Bindings.Num && i < 32; ++i)
			{
				auto Binding = Bindings.Data[i];
				auto Entry = Binding.Index > 0 ? GetItemByIndex(Binding.Index) : nullptr;

				if (!Entry || !Entry->Object || Entry->SerialNumber != Binding.Serial)
					continue;

				FName Name{};
				Name.ComparisonIndex.Value = Binding.Function;
				auto Listener = (UObject*)Entry->Object;
				auto Function = Listener->FindFunction(Name.ToString());

				if (!Function || Function->GetPropertiesSize() > 0x20)
					continue;

				struct { UObject* Item; int Count; uint8 Pad[0x14]; } Parameters{ Item, Added };
				Listener->ProcessEvent(Function, &Parameters);
				++Told;
				Names += " " + Listener->GetName();
			}
		}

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

		if (!Inventory)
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

			if (!Item)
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
