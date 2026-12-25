#pragma once

// 26.x: upgrade benches. They work through a conversation menu whose server half was left out of this exe: both functions that
// start a conversation are empty. So using a bench upgrades the weapon in hand by one rarity right away, for free, since
// players have no gold here.

#include "reboot.h"
#include "menu26.h"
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

	// True if this was an upgrade bench.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Bench)
	{
		if (Fortnite_Version < 26 || ((UObject*)Bench->ClassPrivate)->GetName().find("UpgradeBench") == std::string::npos)
			return false;

		static std::map<AActor*, ULONGLONG> LastUse; // one press can arrive more than once
		auto& Last = LastUse[Controller];

		if (GetTickCount64() - Last < 700)
			return true;

		Last = GetTickCount64();
		Menu26::Dump(Bench, "UpgradeBench");

		auto Pawn = Cast<AFortPlayerPawn>(Controller->GetPawn());
		auto Inventory = Controller->GetWorldInventory();
		auto Weapon = Pawn ? Pawn->GetCurrentWeapon() : nullptr;
		auto Item = Weapon && Inventory ? Inventory->FindItemInstance(Weapon->GetItemEntryGuid()) : nullptr;
		auto Definition = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

		if (!Definition)
		{
			LOG_INFO(LogInteraction, "Upgrade bench: nothing in hand.");
			return true;
		}

		auto Next = GetNextRarity(Definition);

		if (!Next)
		{
			LOG_INFO(LogInteraction, "Upgrade bench: {} has no higher rarity.", Definition->GetFullName());
			return true;
		}

		int Ammo = Item->GetItemEntry()->GetLoadedAmmo();
		auto Guid = Item->GetItemEntry()->GetItemGuid();
		bool bShouldUpdate = false;

		LOG_INFO(LogInteraction, "Upgrade bench: {} becomes {}.", Definition->GetName(), Next->GetName());
		Inventory->RemoveItem(Guid, &bShouldUpdate, 1, true);
		auto Added = Inventory->AddItem(Next, &bShouldUpdate, 1, Ammo);
		Inventory->Update();

		if (!Added.first.empty() && Added.first[0])
			AFortPlayerController::ServerExecuteInventoryItemHook(Controller, Added.first[0]->GetItemEntry()->GetItemGuid());
		else
			LOG_WARN(LogInteraction, "Upgrade bench: the new weapon could not be added.");

		return true;
	}
}
