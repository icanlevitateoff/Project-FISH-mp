#include "FortGadgetItemDefinition.h"
#include "FortAbilitySet.h"
#include "SoftObjectPath.h"
#include "FortPlayerStateAthena.h"
#include "addresses.h"
#include "FortPlayerPawnAthena.h"
#include "FortPlayerControllerAthena.h"

// Nothing with a destructor may live in this frame.
static bool TryRemoveGadget(void* Function, UObject* Definition, void* Interface, UObject* Item)
{
	__try
	{
		((__int64 (*)(UObject*, void*, UObject*))Function)(Definition, Interface, Item);
		return true;
	}
	__except (1)
	{
		return false;
	}
}

void UFortGadgetItemDefinition::UnequipGadgetData(AFortPlayerController* PlayerController, UFortItem* Item)
{
	static auto FortInventoryOwnerInterfaceClass = FindObject<UClass>("/Script/FortniteGame.FortInventoryOwnerInterface");

	if (HasServerFixes())
	{
		bool bWorked = TryRemoveGadget((void*)Addresses::RemoveGadgetData, this, PlayerController->GetInterfaceAddress(FortInventoryOwnerInterfaceClass), Item);
		LOG_INFO(LogDev, "Gadget: took {} from {}: {}.", GetName(), PlayerController->GetName(), bWorked ? "done" : "crashed");
		return;
	}

	__int64 (*RemoveGadgetDataOriginal)(UFortGadgetItemDefinition* a1, __int64 a2, UFortItem* a3) = decltype(RemoveGadgetDataOriginal)(Addresses::RemoveGadgetData);
	RemoveGadgetDataOriginal(this, __int64(PlayerController->GetInterfaceAddress(FortInventoryOwnerInterfaceClass)), Item);

	if (auto CosmeticLoadoutPC = PlayerController->GetCosmeticLoadout())
	{
		if (auto CharacterToApply = CosmeticLoadoutPC->GetCharacter())
		{
			ApplyCID(Cast<AFortPlayerPawn>(PlayerController->GetMyFortPawn()), CharacterToApply); // idk why no automatic
		}
	}
}