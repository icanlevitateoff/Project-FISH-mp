#pragma once

// 8.00 and up: the weapon a vehicle brings along (the Stormwing's guns, the Baller's plunger). It's an item in the player's inventory for
// as long as they sit there. On 27.11 it never came into the hand, so a click fired the player's own gun into the vehicle.

#include "reboot.h"
#include "carbody26.h"
#include "FortPlayerController.h"
#include "FortPlayerPawn.h"
#include "FortWeapon.h"
#include <map>

namespace VehicleWeapon26
{
	struct FGiven
	{
		UFortWeaponItemDefinition* Definition;
		ULONGLONG At;
	};

	inline std::map<UObject*, FGiven> Given; // by the player's controller

	// Puts it into the hand. Returns whether it is there.
	inline bool Equip(AFortPlayerController* Controller, AFortPlayerPawn* Pawn, UFortWeaponItemDefinition* Definition)
	{
		auto Inventory = Controller->GetWorldInventory();

		if (!Inventory || !Definition)
			return false;

		// The one held before comes back after the ride.
		if (auto Held = Pawn->GetCurrentWeapon(); Held && Held->GetWeaponData() != Definition && !Given.contains(Controller))
			AFortPlayerPawn::WeaponBeforeVehicle[Controller] = Held->GetItemEntryGuid();

		if (!Inventory->FindItemInstance(Definition))
		{
			Inventory->AddItem(Definition, nullptr, 1, 9999);
			Inventory->Update();
		}

		// Look it up again: after the update the item that AddItem returns isn't the one in the inventory any more.
		auto Item = Inventory->FindItemInstance(Definition);

		if (Item)
		{
			auto Guid = Item->GetItemEntry()->GetItemGuid();
			AFortPlayerController::ServerExecuteInventoryItemHook(Controller, Guid);

			if (HasServerFixes())
				Controller->ClientEquipItem(Guid, true);
		}

		Given[Controller] = { Definition, GetTickCount64() };
		auto Weapon = Pawn->GetCurrentWeapon();
		bool bInHand = Weapon && Weapon->GetWeaponData() == Definition;
		LOG_INFO(LogDev, "Vehicle weapon: {} for {}, item {}, in hand: {}.", ((UObject*)Definition)->GetName(), Pawn->GetName(), Item ? "there" : "MISSING", Weapon ? Weapon->GetName() : "nothing");
		return bInHand;
	}

	// Once a second for every player: takes it away again when the game didn't tell us that they got out.
	inline void Tick(AFortPlayerController* Controller, AFortPlayerPawn* Pawn)
	{
		auto Found = Given.find(Controller);

		if (!HasServerFixes() || Found == Given.end() || GetTickCount64() - Found->second.At < 2000 || !Pawn || CarBody26::GetCar(Pawn))
			return;

		auto Definition = Found->second.Definition;
		Given.erase(Found);
		LOG_INFO(LogDev, "Vehicle weapon: {} got out, taking {} back.", Pawn->GetName(), ((UObject*)Definition)->GetName());
		Pawn->UnEquipVehicleWeaponDefinition(Definition); // does nothing if it's gone already
	}
}
