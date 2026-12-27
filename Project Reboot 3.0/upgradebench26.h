#pragma once

// 26.x: upgrade benches. They work through a conversation menu whose server half was left out of this exe: both functions that
// start a conversation are empty. So the server shows the bench's menu itself (conversation26.h). If that doesn't work, a second press
// upgrades the weapon in hand right away. Upgrades are free for now.

#include "reboot.h"
#include "menu26.h"
#include "conversation26.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawn.h"
#include "FortWeaponItemDefinition.h"
#include <map>
#include <string>

namespace UpgradeBench26
{
	// The same weapon in the next rarity that exists. Weapons end in their rarity, and the rarities share a folder.
	inline UFortItemDefinition* GetNextRarity(UFortItemDefinition* Definition)
	{
		static const char* Endings[] = { "_C", "_UC", "_R", "_VR", "_SR" };
		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponItemDefinition");
		auto Name = Definition->GetName();
		auto Package = ((UObject*)Definition->GetOutermost())->GetName();
		int Rarity = -1;

		for (int i = 0; i < 5; ++i)
		{
			if (Name.ends_with(Endings[i]) && Package.ends_with(Endings[i]))
				Rarity = i;
		}

		for (int i = Rarity + 1; Rarity != -1 && i < 5; ++i)
		{
			auto Length = std::string(Endings[Rarity]).size();
			auto Path = Package.substr(0, Package.size() - Length) + Endings[i] + "." + Name.substr(0, Name.size() - Length) + Endings[i];
			auto Next = FindObject(Path);

			if (!Next)
				Next = LoadObject(Path, WeaponClass);

			if (Next && WeaponClass && Next->IsA(WeaponClass))
				return (UFortItemDefinition*)Next;
		}

		return nullptr;
	}

	// The weapon in hand and its next rarity.
	inline UFortItem* GetWeapon(AFortPlayerControllerAthena* Controller, UFortItemDefinition*& Next)
	{
		auto Pawn = Cast<AFortPlayerPawn>(Controller->GetPawn());
		auto Inventory = Controller->GetWorldInventory();
		auto Weapon = Pawn ? Pawn->GetCurrentWeapon() : nullptr;
		auto Item = Weapon && Inventory ? Inventory->FindItemInstance(Weapon->GetItemEntryGuid()) : nullptr;
		auto Definition = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;
		Next = Definition ? GetNextRarity(Definition) : nullptr;

		if (!Definition)
		{
			LOG_INFO(LogInteraction, "Upgrade bench: nothing in hand.");
		}
		else if (!Next)
		{
			LOG_INFO(LogInteraction, "Upgrade bench: {} has no higher rarity.", Definition->GetFullName());
		}

		return Item;
	}

	inline void Upgrade(AFortPlayerControllerAthena* Controller)
	{
		UFortItemDefinition* Next = nullptr;
		auto Item = GetWeapon(Controller, Next);

		if (!Item || !Next)
			return;

		auto Inventory = Controller->GetWorldInventory();
		int Ammo = Item->GetItemEntry()->GetLoadedAmmo();
		auto Guid = Item->GetItemEntry()->GetItemGuid();
		bool bShouldUpdate = false;

		LOG_INFO(LogInteraction, "Upgrade bench: {} becomes {}.", Item->GetItemEntry()->GetItemDefinition()->GetName(), Next->GetName());
		Inventory->RemoveItem(Guid, &bShouldUpdate, 1, true);
		auto Added = Inventory->AddItem(Next, &bShouldUpdate, 1, Ammo);
		bool bAdded = !Added.first.empty() && Added.first[0];
		auto NewGuid = bAdded ? Added.first[0]->GetItemEntry()->GetItemGuid() : FGuid{}; // before Update, after it the server didn't know it
		Inventory->Update();

		if (bAdded)
		{
			AFortPlayerController::ServerExecuteInventoryItemHook(Controller, NewGuid);
		}
		else
		{
			LOG_WARN(LogInteraction, "Upgrade bench: the new weapon could not be added.");
		}
	}

	// The nodes are those of the bench's own conversation (NPCLibrary_Conversation_UpgradeBench). False when there is no menu.
	inline bool ShowMenu(AFortPlayerControllerAthena* Controller, AActor* Bench)
	{
		static const wchar_t* Rarities[] = { L"uncommon", L"rare", L"epic", L"legendary" };
		static const char* Endings[] = { "_UC", "_R", "_VR", "_SR" };
		UFortItemDefinition* Next = nullptr;
		auto Item = GetWeapon(Controller, Next);
		std::wstring Text = Item ? L"This weapon can't be upgraded any further." : L"Hold the weapon you want to upgrade.";
		std::vector<Conversation26::FOption> Options;

		if (Item && Next)
		{
			Text = L"Upgrade the weapon in your hands?";

			for (int i = 0; i < 4; ++i)
			{
				if (Next->GetName().ends_with(Endings[i]))
					Text = std::wstring(L"Make the weapon in your hands ") + Rarities[i] + L"?";
			}

			Options.push_back({ L"UPGRADE", L"Conversation.Choice.Category.Service", { 0x417057a3f2538095, 0xd13b006688bea889 }, Upgrade, Next->GetPathName() });
		}

		Options.push_back({ L"BACK", L"Conversation.Choice.Category.Back", { 0x44ea3794fdab423c, 0xf3a2a9f532fffc88 }, nullptr });
		return Conversation26::Show(Controller, Bench, L"UPGRADE BENCH", Text, { 0x41e26c90211b436f, 0x0261b30a42225f90 }, Options);
	}

	// True if this was an upgrade bench.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Bench)
	{
		if (!HasLateFixes() && Fortnite_Version < 26 || ((UObject*)Bench->ClassPrivate)->GetName().find("UpgradeBench") == std::string::npos)
			return false;

		static std::map<AActor*, ULONGLONG> LastUse; // one press can arrive more than once
		auto& Last = LastUse[Controller];

		if (GetTickCount64() - Last < 700)
			return true;

		Last = GetTickCount64();
		Menu26::Dump(Bench, "UpgradeBench");

		// Pressed again and never got an answer from a menu: it isn't there.
		bool bNoMenu = Conversation26::Find(Controller) && !Conversation26::bWorks;

		if (bNoMenu)
			Conversation26::Close(Controller, "it doesn't seem to show");

		if (bNoMenu || !ShowMenu(Controller, Bench))
			Upgrade(Controller);

		return true;
	}
}
