#pragma once

// Weapons put away while one of their abilities still runs. 24.40's ODM gear left three of them running for the rest of the
// match, long after it was dropped, and from then on the player's game wouldn't swap a full slot for a pickup (FISH, 27
// December). So end what a weapon left behind once the player no longer has it. While it is only put away, its abilities may
// be waiting: 25.30's grapple gloves start the one that does the grappling once, and never again if it is cancelled.
// The ODM gear is the exception, it blocked the pickups while still carried.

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
		static bool bAlsoCarried = std::abs(Fortnite_Version - 24.40) < 0.001;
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
			auto Source = Weak->Get();

			if (!Source || Source->InternalIndex != Weak->ObjectIndex || Source == Held || !Source->IsA(WeaponClass)
				|| !bAlsoCarried && (!Inventory || Inventory->FindItemInstance(((AFortWeapon*)Source)->GetItemEntryGuid())))
			{
				Seen.erase({ ASC, Handle });
				continue;
			}

			auto& [Since, Tries] = Seen.try_emplace({ ASC, Handle }, Time, 0).first->second;

			if (Time - Since < 2000 || Tries >= 2)
				continue;

			++Tries;
			Left[Handle] = Source->GetName();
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
