#pragma once

// 26.00 and up: mending machines. They sell healing items for gold bars, and patch players up. The prices are those of Chapter 3 Season 4,
// which guides for Chapter 5 Season 2 still give for the medkit, the shield potion and Patch Up (PC Gamer, Dexerto). The nodes are those
// of the machines' own conversation (NPCLibrary_Conversation_VendingMachine_Medical).

#include "reboot.h"
#include "conversation26.h"
#include "FortInventory.h"
#include "FortPickup.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawn.h"
#include <cmath>
#include <string>
#include <vector>

namespace Mending26
{
	struct FWare
	{
		const wchar_t* Text;
		int Price;
		Conversation26::FNode Node;
		const char* Names[2]; // Chapter 5's item, and the one before it
		UFortItemDefinition* Item = nullptr;
	};

	inline FWare Wares[] = {
		{ L"BANDAGE", 10, { 0x49a1e9398dbde0dd, 0x2927df79487dd491 }, { "WID_Paprika_Bandage", "Athena_Bandage" } },
		{ L"SMALL SHIELD POTION", 30, { 0x4c83054be52f1f78, 0x8eb6ef8068300285 }, { "WID_Paprika_ShieldSmall", "Athena_ShieldSmall" } },
		{ L"MED KIT", 50, { 0x49d44250fbc17867, 0x87af833e392e62b7 }, { "WID_Paprika_MedBox", "Athena_Medkit" } },
		{ L"SHIELD POTION", 120, { 0x46e4228377c2f806, 0xc344023a01df8db0 }, { "WID_Paprika_ShieldPot", "Athena_Shields" } },
	};

	constexpr int PatchUpPrice = 100;
	constexpr float FullHealth = 100; // the game's own node wants less than this

	inline bool Is(AActor* Machine)
	{
		return ((UObject*)Machine->ClassPrivate)->GetName().find("VendingMachine_E_Mending") != std::string::npos;
	}

	inline void FindItems()
	{
		static ULONGLONG LastLook = 0;
		bool bMissing = false;

		for (auto& Ware : Wares)
			bMissing |= !Ware.Item;

		if (!bMissing || LastLook && GetTickCount64() - LastLook < 5000)
			return;

		LastLook = GetTickCount64();
		int First = Fortnite_Version >= 28 ? 0 : 1;

		for (auto Object : GetAllObjectsOfClass(FindObject<UClass>(L"/Script/FortniteGame.FortItemDefinition")))
		{
			auto Name = Object->GetName();

			for (auto& Ware : Wares)
			{
				if (!Ware.Item && Name == Ware.Names[First])
				{
					Object->AddToRoot();
					Ware.Item = (UFortItemDefinition*)Object;
				}
			}
		}

		for (auto& Ware : Wares)
			LOG_INFO(LogInteraction, "Mending machine: {} is {}.", Ware.Names[First], Ware.Item ? "for sale" : "NOT loaded");
	}

	inline UFortItem* GetBars(AFortPlayerControllerAthena* Controller)
	{
		auto Inventory = Controller->GetWorldInventory();

		if (!Inventory)
			return nullptr;

		auto& Items = Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Definition = Items.at(i) ? (UObject*)Items.at(i)->GetItemEntry()->GetItemDefinition() : nullptr;

			if (Definition && Definition->GetName() == "Athena_WadsItemData")
				return Items.at(i);
		}

		return nullptr;
	}

	inline int CountBars(AFortPlayerControllerAthena* Controller)
	{
		auto Bars = GetBars(Controller);
		return Bars ? Bars->GetItemEntry()->GetCount() : 0;
	}

	inline bool Pay(AFortPlayerControllerAthena* Controller, int Price)
	{
		auto Bars = GetBars(Controller);

		if (!Bars || Bars->GetItemEntry()->GetCount() < Price)
			return false;

		auto Guid = Bars->GetItemEntry()->GetItemGuid();
		bool bShouldUpdate = false;

		if (!Controller->GetWorldInventory()->RemoveItem(Guid, &bShouldUpdate, Price))
			return false;

		Controller->GetWorldInventory()->Update();
		return true;
	}

	inline bool ShowMenu(AFortPlayerControllerAthena* Controller, AActor* Machine, const std::wstring& Text = L"What would you like?");

	inline void Refuse(AFortPlayerControllerAthena* Controller, AActor* Machine, int Price)
	{
		LOG_INFO(LogInteraction, "Mending machine: {} has {} gold bars, {} are needed.", Controller->GetName(), CountBars(Controller), Price);
		ShowMenu(Controller, Machine, L"That costs " + std::to_wstring(Price) + L" gold bars. You have " + std::to_wstring(CountBars(Controller)) + L".");
	}

	inline void Buy(AFortPlayerControllerAthena* Controller, AActor* Machine, FWare& Ware)
	{
		auto Pawn = Controller->GetMyFortPawn();

		if (!Pawn || !Ware.Item)
			return;

		if (!Pay(Controller, Ware.Price))
			return Refuse(Controller, Machine, Ware.Price);

		// Out of the front, towards whoever bought it.
		auto At = Machine->GetActorLocation(), Player = Pawn->GetActorLocation();
		double X = Player.X - At.X, Y = Player.Y - At.Y, Length = std::sqrt(X * X + Y * Y);

		if (Length > 1)
		{
			At.X += X / Length * 90;
			At.Y += Y / Length * 90;
		}

		At.Z = Player.Z + 30;

		PickupCreateData Data;
		Data.ItemEntry = FFortItemEntry::MakeItemEntry(Ware.Item, 1);
		Data.SpawnLocation = At;
		Data.bToss = true;
		Data.bRandomRotation = true;
		Data.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
		Data.bShouldFreeItemEntryWhenDeconstructed = true;
		AFortPickup::SpawnPickup(Data);
		LOG_INFO(LogInteraction, "Mending machine: {} bought {} for {} gold bars, {} left.", Controller->GetName(), ((UObject*)Ware.Item)->GetName(), Ware.Price, CountBars(Controller));
	}

	inline void PatchUp(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		auto Pawn = Controller->GetMyFortPawn();
		float Health = Pawn ? Pawn->GetHealth() : FullHealth;

		if (Health <= 0 || Health >= FullHealth)
			return;

		if (!Pay(Controller, PatchUpPrice))
			return Refuse(Controller, Machine, PatchUpPrice);

		Pawn->SetHealth(FullHealth);
		LOG_INFO(LogInteraction, "Mending machine: patched {} up from {:.0f} to {:.0f} health, {} gold bars left.", Controller->GetName(), Health, Pawn->GetHealth(), CountBars(Controller));
	}

	inline bool ShowMenu(AFortPlayerControllerAthena* Controller, AActor* Machine, const std::wstring& Text)
	{
		std::vector<Conversation26::FOption> Options;
		auto Pawn = Controller->GetMyFortPawn();
		FindItems();

		if (Pawn && Pawn->GetHealth() < FullHealth)
		{
			Options.push_back({ L"PATCH UP (" + std::to_wstring(PatchUpPrice) + L" GOLD)", L"Conversation.Choice.Category.Service", { 0x4d789f00c9036adb, 0x92c3c2fb2c62e495 },
				[Machine](AFortPlayerControllerAthena* Buyer) { PatchUp(Buyer, Machine); } });
		}

		for (auto& Ware : Wares)
		{
			if (!Ware.Item)
				continue;

			auto Pointer = &Ware;
			Options.push_back({ L"BUY " + std::wstring(Ware.Text) + L" (" + std::to_wstring(Ware.Price) + L" GOLD)", L"Conversation.Choice.Category.Service", Ware.Node,
				[Machine, Pointer](AFortPlayerControllerAthena* Buyer) { Buy(Buyer, Machine, *Pointer); }, ((UObject*)Ware.Item)->GetPathName() });
		}

		Options.push_back({ L"BACK", L"Conversation.Choice.Category.Back", { 0x487fcca8e55cf2cf, 0xd5ebf8e58ea76082 }, nullptr });
		return Conversation26::Show(Controller, Machine, L"MENDING MACHINE", Text, { 0x42360fa3fe81d2bf, 0x54df902f7893ed8e }, Options);
	}

	inline void Use(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		static std::map<AActor*, ULONGLONG> LastUse; // one press can arrive more than once
		auto& Last = LastUse[Controller];

		if (GetTickCount64() - Last < 700)
			return;

		Last = GetTickCount64();

		if (!ShowMenu(Controller, Machine))
			LOG_WARN(LogInteraction, "Mending machine: its menu can't be shown to {}.", Controller->GetName());
	}
}
