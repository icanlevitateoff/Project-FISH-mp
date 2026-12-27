#pragma once

// Weapons put away while one of their abilities still runs. 24.40's ODM gear left three of them running for the rest of the
// match, long after it was dropped, and from then on the player's game wouldn't swap a full slot for a pickup (FISH, 27
// December). So end what an earlier weapon left behind, also when that weapon is gone: 27.11's grapple gun starts GA_Athena_HookDestroy
// whenever its last owner is hit, and until that ends the player can't switch, pick up or build (FISH, 27 December).
// The exception: 25.30's grapple gloves start the ability that does the grappling once, and never again if it is cancelled.

#include "reboot.h"
#include "hidingprop26.h"
#include "FortInventory.h"
#include "FortWeapon.h"
#include <map>
#include <utility>

namespace Leftovers26
{
	// Once a second for every player.
	inline void Tick(UObject* ASC, AActor* Pawn, AFortInventory* Inventory)
	{
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeapon");
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);
		static int SourceOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "SourceObject", false);
		static int ActiveOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static std::map<std::pair<UObject*, int>, std::pair<ULONGLONG, int>> Seen; // when it was first left behind, and how often we tried
		int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;
		int WeaponOffset = Pawn ? Pawn->GetOffset("CurrentWeapon", false) : -1;
		auto Held = WeaponOffset != -1 ? Pawn->Get<UObject*>(WeaponOffset) : nullptr;

		if (!HasServerFixes() || !Held || !SpecStruct || !WeaponClass || ContainerOffset == -1 || ItemsOffset == -1 || AbilityOffset == -1 || HandleOffset == -1
			|| SourceOffset == -1 || ActiveOffset == -1)
			return;

		auto& Items = *(TArray<uint8>*)((uint8*)ASC + ContainerOffset + ItemsOffset);
		auto Time = GetTickCount64();
		std::map<int, std::string> Left; // by handle

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Spec = (uint8*)Items.Data + (size_t)i * SpecStruct->GetPropertiesSize();
			auto Ability = *(UObject**)(Spec + AbilityOffset);
			int Handle = *(int*)(Spec + HandleOffset);

			if (!Ability || !Spec[ActiveOffset])
			{
				Seen.erase({ ASC, Handle });
				continue;
			}

			auto Weak = (FWeakObjectPtr*)(Spec + SourceOffset);
			auto Item = Weak->ObjectIndex > 0 && Weak->ObjectSerialNumber > 0 ? GetItemByIndex(Weak->ObjectIndex) : nullptr;
			auto Source = Item && Item->SerialNumber == Weak->ObjectSerialNumber ? Item->Object : nullptr;
			bool bGone = !Source && Weak->ObjectSerialNumber > 0;
			auto Name = Ability->GetName();
			bool bHook = Name.find("HookDestroy") != std::string::npos;

			bool bLeft = bGone || Source && Source != Held && Source->IsA(WeaponClass);

			// While the gloves are carried, theirs waits for the next grapple.
			if (bLeft && !bGone && Name.find("GrappleParent") != std::string::npos
				&& (!Inventory || Inventory->FindItemInstance(((AFortWeapon*)Source)->GetItemEntryGuid())))
				bLeft = false;

			if (!bLeft)
			{
				Seen.erase({ ASC, Handle });
				continue;
			}

			auto& [Since, Tries] = Seen.try_emplace({ ASC, Handle }, Time, 0).first->second;

			if (Time - Since < (bHook ? 500 : bGone ? 10000 : 2000) || // a used up item may still be healing
				Tries >= 2)
				continue;

			++Tries;
			Left[Handle] = Source ? Source->GetName() : "a weapon that is gone";
		}

		if (Left.empty())
			return;

		for (auto& Ability : HidingProp26::GetRunning(ASC, ""))
		{
			auto Found = Left.find(Ability.Handle);

			if (Found == Left.end())
				continue;

			// Some can't be cancelled, so the second time it is simply ended.
			bool bSecond = Seen[{ ASC, Ability.Handle }].second > 1;

			for (auto Instance : Ability.Instances)
			{
				if (bSecond)
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_EndAbility").Call(Instance);
				else
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Instance);
			}

			static FLogBudget Budget{ 80 };

			if (Budget.Take())
			{
				LOG_INFO(LogAbilities, "Leftovers: {} {}, still running for {}, which was put away ({} running).", bSecond ? "ended" : "cancelled", Ability.Name, Found->second,
					Ability.Instances.size());
			}
		}
	}
}
