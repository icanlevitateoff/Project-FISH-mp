#pragma once

// 26.x diagnostics for consumables (shield potions, shockwaves, bush bombs): the ability starts on the server and the
// client's target data arrives, but nothing comes of it. Logs the blueprint events each ability runs on the server, and
// whether the target data matches the ability that is waiting for it. Read-only.

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include <unordered_map>
#include <format>
#include <string>

namespace AbilityTrace26
{
	enum class EKind { None, AbilityEvent, TargetData, EndAbility };

	struct FSeen
	{
		EKind Kind = EKind::None;
		int Count = 0;
	};

	inline std::unordered_map<UFunction*, FSeen> Seen;

	inline EKind Classify(UFunction* Function)
	{
		auto Name = Function->GetName();

		if (Name == "ServerSetReplicatedTargetData")
			return EKind::TargetData;

		if (Name == "ServerEndAbility" || Name == "ServerCancelAbility")
			return EKind::EndAbility;

		// A blueprint function's outer is its class: is that a gameplay ability?
		auto Outer = Function->GetOuter();
		static auto ClassClass = FindObject<UClass>(L"/Script/CoreUObject.Class");
		static auto AbilityClass = FindObject<UClass>(L"/Script/GameplayAbilities.GameplayAbility");

		if (!Outer || !ClassClass || !AbilityClass || !Outer->IsA(ClassClass))
			return EKind::None;

		for (auto Class = (UStruct*)Outer; Class; Class = Class->GetSuperStruct())
		{
			if (Class == (UStruct*)AbilityClass)
				return EKind::AbilityEvent;
		}

		return EKind::None;
	}

	inline int CurrentKey(void* Key)
	{
		static int Offset = FindOffsetStruct("/Script/GameplayAbilities.PredictionKey", "Current", false);
		return Offset == -1 ? -1 : *(int16_t*)(__int64(Key) + Offset);
	}

	// "GA_X_C active 1, instance GA_X_C_12 waiting on key 34"
	inline std::string DescribeSpec(UAbilitySystemComponent* ASC, FGameplayAbilitySpecHandle Handle)
	{
		auto Spec = ASC->FindAbilitySpecFromHandle(Handle);

		if (!Spec)
			return "no such ability on the server";

		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int InstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "NonReplicatedInstances", false);
		static int ReplicatedInstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ReplicatedInstances", false);
		static int KeyOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilityActivationInfo", "PredictionKeyWhenActivated", false);

		auto Ability = Spec->GetAbility();
		auto Result = std::format("{} active {}", Ability ? Ability->GetName() : std::string("null"),
			ActiveCountOffset > 0 ? (int)*(uint8*)(__int64(Spec) + ActiveCountOffset) : -1);

		// 26.30: if this is set, the engine refuses to apply effects without a valid prediction key.
		if (Fortnite_Version == 26.30)
			Result += std::format(", net simulated {}", (int)*(uint8*)(__int64(ASC) + 0x7b8));

		for (int Offset : { InstancesOffset, ReplicatedInstancesOffset })
		{
			if (Offset <= 0)
				continue;

			auto& Instances = *(TArray<UObject*>*)(__int64(Spec) + Offset);

			for (int i = 0; i < Instances.Num() && i < 4; ++i)
			{
				auto Instance = Instances.at(i);
				int InfoOffset = Instance ? Instance->GetOffset("CurrentActivationInfo", false) : -1;

				if (InfoOffset != -1 && KeyOffset != -1)
					Result += std::format(", instance {} waiting on key {}", Instance->GetName(), CurrentKey((uint8*)Instance + InfoOffset + KeyOffset));
			}
		}

		return Result;
	}

	inline FGameplayAbilitySpecHandle ReadHandle(const char* Param, const char* Function, void* Parameters)
	{
		FGameplayAbilitySpecHandle Handle;
		int Offset = FindOffsetStruct(std::string("/Script/GameplayAbilities.AbilitySystemComponent.") + Function, Param, false);
		Handle.Handle = Offset == -1 ? 0 : *(int*)(__int64(Parameters) + Offset);
		return Handle;
	}

	// Returns true if After should run once the function has.
	inline bool Before(UObject* Object, UFunction* Function, void* Parameters)
	{
		auto It = Seen.find(Function);

		if (It == Seen.end())
			It = Seen.emplace(Function, FSeen{ Classify(Function) }).first;

		auto& Entry = It->second;

		if (Entry.Kind == EKind::None)
			return false;

		if (Entry.Kind == EKind::AbilityEvent)
		{
			if (Entry.Count++ < 12)
				LOG_INFO(LogAbilities, "AbilityEvent: {} on {}", Function->GetName(), Object->GetName());

			return false;
		}

		if (!Parameters || Entry.Count++ >= 150)
			return false;

		auto ASC = (UAbilitySystemComponent*)Object;

		if (Entry.Kind == EKind::EndAbility)
		{
			LOG_INFO(LogAbilities, "{}: {}", Function->GetName(), DescribeSpec(ASC,
				Function->GetName() == "ServerEndAbility" ? ReadHandle("AbilityToEnd", "ServerEndAbility", Parameters) : ReadHandle("AbilityToCancel", "ServerCancelAbility", Parameters)));
			return false;
		}

		static const std::string Path = "/Script/GameplayAbilities.AbilitySystemComponent.ServerSetReplicatedTargetData";
		static int OriginalKeyOffset = FindOffsetStruct(Path, "AbilityOriginalPredictionKey", false);
		static int DataOffset = FindOffsetStruct(Path, "ReplicatedTargetDataHandle", false);

		// FGameplayAbilityTargetDataHandle: a uint8 id, then TArray<TSharedPtr<FGameplayAbilityTargetData>> at 8.
		int DataCount = DataOffset == -1 ? -1 : *(int*)(__int64(Parameters) + DataOffset + 0x10);

		LOG_INFO(LogAbilities, "TargetData: key {}, {} entries, for {}", OriginalKeyOffset == -1 ? -1 : CurrentKey((uint8*)Parameters + OriginalKeyOffset),
			DataCount, DescribeSpec(ASC, ReadHandle("AbilityHandle", "ServerSetReplicatedTargetData", Parameters)));
		return true;
	}

	inline void After(UObject* Object, UFunction* Function, void* Parameters)
	{
		LOG_INFO(LogAbilities, "TargetData handled: {}", DescribeSpec((UAbilitySystemComponent*)Object, ReadHandle("AbilityHandle", "ServerSetReplicatedTargetData", Parameters)));
	}

	// 26.30: UFortConsumableItemDefinition::ConsumeItem(const FGameplayEventData&), called by potion blueprints. It
	// removes the item from the target's controller first, then applies the item's effects.
	inline void(__fastcall* ConsumeItemOriginal)(UObject* ItemDefinition, uint8* EventData) = nullptr;

	inline void __fastcall ConsumeItemHook(UObject* ItemDefinition, uint8* EventData)
	{
		auto Target = EventData ? *(UObject**)(EventData + 0x10) : nullptr;
		LOG_INFO(LogAbilities, "ConsumeItem: {} on {}", ItemDefinition ? ItemDefinition->GetName() : "null", Target ? Target->GetName() : "no target (does nothing)");
		ConsumeItemOriginal(ItemDefinition, EventData);
	}

	// 26.30: FortAbilityTask_PlayMontageWaitTarget got the client's target data. The arguments are only passed through.
	inline void(__fastcall* MontageTargetDataOriginal)(UObject* Task, void* Data, void* Tag, void* Unused) = nullptr;

	inline void __fastcall MontageTargetDataHook(UObject* Task, void* Data, void* Tag, void* Unused)
	{
		LOG_INFO(LogAbilities, "MontageWaitTarget got target data: {}", Task ? Task->GetName() : "null");
		MontageTargetDataOriginal(Task, Data, Tag, Unused);
	}
}
