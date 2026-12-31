#pragma once

// 28.00: this season's heals work bit by bit while the player walks slowly. FISH stopped one early (by taking another item in hand) and
// stayed slow. What slows is an effect on the player that the heal should take away when it ends. So remember which effects there were
// when the heal began, look again shortly after it ended, and take away the slowing one that's still there.
// Log lines start with "Slow heal:".

#include "reboot.h"
#include "abilitytrace26.h"
#include "animals26.h"
#include "fishbots.h"
#include "npcs26.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace SlowHeal28
{
	struct FEffect
	{
		UObject* Definition; // the default object of its class
		float Duration; // -1: until it's taken away
		std::string Text; // name and what it changes
		bool bSpeed; // changes a speed
	};

	// The effects that are on a player, or on anything else with abilities.
	inline std::vector<FEffect> GetEffects(UObject* ASC)
	{
		static const std::string Folder = "/Script/GameplayAbilities.";
		static int ContainerOffset = ASC->GetOffset("ActiveGameplayEffects", false);
		static int ListOffset = FindOffsetStruct(Folder + "ActiveGameplayEffectsContainer", "GameplayEffects_Internal", false);
		static auto EffectStruct = FindObject<UStruct>("/Script/GameplayAbilities.ActiveGameplayEffect");
		static int Size = EffectStruct ? EffectStruct->GetPropertiesSize() + 7 & ~7 : 0;
		static int SpecOffset = FindOffsetStruct(Folder + "ActiveGameplayEffect", "Spec", false);
		static int DefinitionOffset = FindOffsetStruct(Folder + "GameplayEffectSpec", "Def", false);
		static int DurationOffset = FindOffsetStruct(Folder + "GameplayEffectSpec", "Duration", false);
		static auto ModifierStruct = FindObject<UStruct>("/Script/GameplayAbilities.GameplayModifierInfo");
		static int ModifierSize = ModifierStruct ? ModifierStruct->GetPropertiesSize() + 7 & ~7 : 0;
		static int AttributeOffset = FindOffsetStruct(Folder + "GameplayModifierInfo", "Attribute", false);
		static int NameOffset = FindOffsetStruct(Folder + "GameplayAttribute", "AttributeName", false);
		std::vector<FEffect> Result;

		// The definition comes first in a spec, so 0 is right for it. The others can't be at the start.
		if (ContainerOffset <= 0 || ListOffset <= 0 || Size <= 0 || SpecOffset <= 0 || DefinitionOffset < 0)
		{
			static bool bLogged = false;

			if (!bLogged)
			{
				bLogged = true;
				LOG_WARN(LogAbilities, "Slow heal: can't read a player's effects ({} {} {} {} {}).", ContainerOffset, ListOffset, Size, SpecOffset, DefinitionOffset);
			}

			return Result;
		}

		auto& List = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ListOffset);

		for (int i = 0; i < List.Num() && i < 200; ++i)
		{
			auto Spec = (uint8*)List.Data + (size_t)i * Size + SpecOffset;
			uint64 Value = 0;

			if (!Animals26::Read(Spec + DefinitionOffset, &Value, sizeof(Value)))
				break;

			auto Definition = Npcs26::AsObject(Value);

			if (!Definition)
				continue;

			FEffect Effect{ Definition, DurationOffset > 0 ? *(float*)(Spec + DurationOffset) : 0.f, ((UObject*)Definition->ClassPrivate)->GetName(), false };
			int ModifiersOffset = Definition->GetOffset("Modifiers", false);

			if (ModifiersOffset > 0 && ModifierSize > 0 && AttributeOffset >= 0 && NameOffset >= 0)
			{
				auto& Modifiers = Definition->Get<TArray<uint8>>(ModifiersOffset);

				for (int m = 0; m < Modifiers.Num() && m < 12; ++m)
				{
					struct { wchar_t* Text; int Num, Max; } Name{};
					wchar_t Text[64]{};

					if (!Animals26::Read((uint8*)Modifiers.Data + (size_t)m * ModifierSize + AttributeOffset + NameOffset, &Name, sizeof(Name)) || Name.Num <= 1 || Name.Num > 64
						|| !Animals26::Read(Name.Text, Text, (size_t)(Name.Num - 1) * 2))
						continue;

					std::string Attribute;

					for (auto Letter = Text; *Letter; ++Letter)
						Attribute += (char)*Letter;

					Effect.Text += (m ? "+" : ":") + Attribute;
					Effect.bSpeed |= Attribute.find("Speed") != std::string::npos;
				}
			}

			Result.push_back(Effect);
		}

		return Result;
	}

	inline void RemoveEffect(UObject* ASC, UObject* Definition)
	{
		static FishBots::FnCall Remove("/Script/GameplayAbilities.AbilitySystemComponent.RemoveActiveGameplayEffectBySourceEffect");
		Remove.Reset().Set<UObject*>("GameplayEffect", (UObject*)Definition->ClassPrivate).Set<int>("StacksToRemove", -1).Call(ASC);
	}

	struct FSpeed { void* VFTable; float Base, Current; };

	// The number that all of a player's speeds are multiplied with, or nullptr.
	inline FSpeed* GetMultiplier(AFortPawn* Pawn)
	{
		static int SetOffset = Pawn->GetOffset("MovementSet", false);
		auto Set = SetOffset > 0 ? Npcs26::AsObject(*(uint64*)(__int64(Pawn) + SetOffset)) : nullptr;
		static int Offset = -2;

		if (Set && Offset == -2)
			Offset = Set->GetOffset("SpeedMultiplier", false);

		return Set && Offset > 0 ? &Set->Get<FSpeed>(Offset) : nullptr;
	}

	struct FHealing
	{
		int Index = -1; // of the ability system
		AFortPawn* Pawn = nullptr;
		int PawnIndex = -1;
		std::set<UObject*> Active; // heals that run, only compared
		std::vector<UObject*> Before; // effects from before the first of them
		float Multiplier = 0.f;
		ULONGLONG Since = 0, EndedAt = 0;
		std::string Heal;
	};

	inline std::map<UObject*, FHealing> Healings; // by ability system

	inline bool IsHeal(UObject* Ability)
	{
		static std::unordered_map<UObject*, bool> Classes;
		auto [Found, bNew] = Classes.try_emplace((UObject*)Ability->ClassPrivate);

		if (bNew)
		{
			auto Name = Found->first->GetName();
			Found->second = Name.find("MedConsumable") != std::string::npos;
		}

		return Found->second;
	}

	inline void Watch(UObject* Ability, UFunction* Event)
	{
		if (!Is2800() || !IsHeal(Ability))
			return;

		auto Name = Event->GetName();
		bool bStart = Name == "K2_ActivateAbility" || Name == "K2_ActivateAbilityFromEvent";

		if (!bStart && Name != "K2_OnEndAbility")
			return;

		static FishBots::FnCall GetASC("/Script/GameplayAbilities.GameplayAbility.GetAbilitySystemComponentFromActorInfo");
		auto ASC = GetASC.Reset().Call(Ability) ? GetASC.Get<UObject*>("ReturnValue") : nullptr;

		if (!ASC)
			return;

		if (!bStart)
		{
			if (auto Found = Healings.find(ASC); Found != Healings.end())
			{
				Found->second.Active.erase(Ability);

				if (Found->second.Active.empty())
					Found->second.EndedAt = GetTickCount64();
			}

			return;
		}

		auto Pawn = AbilityTrace26::GetAvatar(Ability);

		if (!Pawn)
			return;

		auto& Healing = Healings[ASC];

		// One heal right after another: what was there before the first counts.
		if (Healing.Index != ASC->InternalIndex || Healing.PawnIndex != Pawn->InternalIndex)
		{
			Healing = {};
			Healing.Index = ASC->InternalIndex;
			Healing.Pawn = Pawn;
			Healing.PawnIndex = Pawn->InternalIndex;

			for (auto& Effect : GetEffects(ASC))
				Healing.Before.push_back(Effect.Definition);

			if (auto Multiplier = GetMultiplier(Pawn))
				Healing.Multiplier = Multiplier->Current;
		}

		Healing.Heal = ((UObject*)Ability->ClassPrivate)->GetName();
		Healing.Active.insert(Ability);
		Healing.Since = GetTickCount64();
		Healing.EndedAt = 0;
	}

	inline void Finish(UObject* ASC, const FHealing& Healing)
	{
		static FLogBudget Budget{ 25 };
		std::string Left, Removed;

		for (auto& Effect : GetEffects(ASC))
		{
			if (std::find(Healing.Before.begin(), Healing.Before.end(), Effect.Definition) != Healing.Before.end())
				continue;

			bool bNamed = Animals26::Has(Effect.Text, { "Slow", "MedConsumable", "Consumable_Movement", "MovementSpeed" });

			if (Effect.Duration < 0.f && (Effect.bSpeed || bNamed))
			{
				RemoveEffect(ASC, Effect.Definition);
				Removed += " " + Effect.Text;
			}
			else
			{
				Left += std::format(" {} ({:.1f} s)", Effect.Text, Effect.Duration);
			}
		}

		auto Multiplier = GetMultiplier(Healing.Pawn);

		// No effect to blame, and still slower than before.
		if (Multiplier && Removed.empty() && Left.empty() && Multiplier->Current > 0.f && Multiplier->Current < Healing.Multiplier - 0.01f)
		{
			Removed = std::format(" nothing, but put the speed back from {:.2f}", Multiplier->Current);
			Multiplier->Current = Healing.Multiplier;
		}

		if (Budget.Take())
			LOG_INFO(LogAbilities, "Slow heal: after {} of {}: speed multiplier {:.2f}, was {:.2f}; took away:{}; other new effects:{}.", Healing.Heal, Healing.Pawn->GetName(),
				Multiplier ? Multiplier->Current : -1.f, Healing.Multiplier, Removed.empty() ? " nothing" : Removed, Left.empty() ? " none" : Left);
	}

	// Every server tick.
	inline void Tick()
	{
		auto Time = GetTickCount64();

		for (auto It = Healings.begin(); It != Healings.end();)
		{
			auto& Healing = It->second;

			if (GetObjectByIndex(Healing.Index) != It->first || GetObjectByIndex(Healing.PawnIndex) != Healing.Pawn)
			{
				It = Healings.erase(It);
				continue;
			}

			if (Healing.EndedAt ? Time - Healing.EndedAt < 700 : Time - Healing.Since < 30000)
			{
				++It;
				continue;
			}

			if (Healing.EndedAt)
				Finish(It->first, Healing);

			It = Healings.erase(It);
		}
	}
}
