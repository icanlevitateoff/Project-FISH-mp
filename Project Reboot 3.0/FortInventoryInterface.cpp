#include "FortInventoryInterface.h"

#include "reboot.h"
#include "knownaddresses.h"
#include "FortPlayerControllerAthena.h"
#include "abilitytrace26.h"

char UFortInventoryInterface::RemoveInventoryItemHook(__int64 a1, FGuid a2, int Count, char bForceRemoveFromQuickBars, char bForceRemoval)
{
	// kms bruh

	static auto FortPlayerControllerSuperSize = (*(UClass**)(__int64(FindObject<UClass>("/Script/FortniteGame.FortPlayerController")) + Offsets::SuperStruct))->GetPropertiesSize();
	int SuperAdditionalOffset = Engine_Version >= 427 ? 16 : 8;
	auto ControllerObject = (UObject*)(__int64(a1) - (FortPlayerControllerSuperSize + SuperAdditionalOffset));

	// Where IFortInventoryOwnerInterface sits in the controller (from the exe).
	static const __int64 InterfaceOffset = Fortnite_Version == 26.30 ? 0x8b8 : KnownAddresses::GetRaw("RemoveInventoryItemFrom");

	if (InterfaceOffset)
	{
		// The exe shares this function's code between 16 vtables, so other classes land here too. Reading those as a
		// controller would touch random memory: only take over for the player controller's own interface.
		static auto DefaultController = FindObject<UObject>(L"/Script/FortniteGame.Default__FortPlayerControllerAthena");

		if (!DefaultController || *(void**)a1 != *(void**)(__int64(DefaultController) + InterfaceOffset))
		{
			static int Logged = 0;

			if (Logged++ < 5)
				LOG_INFO(LogDev, "RemoveInventoryItem: called for another class, passing it on.");

			return RemoveInventoryItemOriginal ? RemoveInventoryItemOriginal(a1, a2, Count, bForceRemoveFromQuickBars, bForceRemoval) : false;
		}

		ControllerObject = (UObject*)(__int64(a1) - InterfaceOffset);
		++AbilityTrace26::ItemsRemoved;
		LOG_INFO(LogDev, "RemoveInventoryItem: {} x{}.", ControllerObject->GetName(), Count);
	}

	// LOG_INFO(LogDev, "bForceRemoval: {}", (bool)bForceRemoval);
	// LOG_INFO(LogDev, "FortPlayerControllerSuperSize: {}", FortPlayerControllerSuperSize);
	// LOG_INFO(LogDev, "ControllerObject: {}", ControllerObject->GetFullName());

	// LOG_INFO(LogDev, __FUNCTION__);

	if (!ControllerObject)
		return false;

	auto PlayerController = Cast<AFortPlayerControllerAthena>(ControllerObject);

	if (!PlayerController)
		return false;

	auto WorldInventory = PlayerController->GetWorldInventory();

	if (!WorldInventory)
		return false;

	if (!Globals::bInfiniteAmmo)
	{
		bool bShouldUpdate = false;
		auto Instance = Fortnite_Version >= 26 ? WorldInventory->FindItemInstance(a2) : nullptr;
		auto Definition = Instance ? Instance->GetItemEntry()->GetItemDefinition() : nullptr;
		int CountBefore = Instance ? Instance->GetItemEntry()->GetCount() : 0;

		WorldInventory->RemoveItem(a2, &bShouldUpdate, Count, bForceRemoval);

		if (Fortnite_Version >= 26)
		{
			static int Logged = 0;
			auto Left = WorldInventory->FindItemInstance(a2);

			if (Logged++ < 300)
				LOG_INFO(LogDev, "RemoveInventoryItem: {} x{}, had {}, {}.", Definition ? Definition->GetName() : "an item we don't hold", Count, CountBefore,
					Left ? std::format("{} left", Left->GetItemEntry()->GetCount()) : "gone now");
		}

		if (bShouldUpdate)
			WorldInventory->Update();
	}

	if (Engine_Version < 424) // doesnt work on c2+ idk why
	{
		auto Pawn = PlayerController->GetMyFortPawn();

		if (Pawn)
		{
			auto CurrentWeapon = Pawn->GetCurrentWeapon();

			if (CurrentWeapon)
				WorldInventory->CorrectLoadedAmmo(CurrentWeapon->GetItemEntryGuid(), CurrentWeapon->GetAmmoCount());
		}
	}

	return true;
}