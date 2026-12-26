#pragma once

// 26.30: the Rocket Ram stops halfway sometimes: it winds up, doesn't launch, and then blocks every next try (19:55 on 26 December,
// after the Witch Broom had been used; the three times it worked nobody had a broom). So end what is left of the broom first,
// write down what the player has on them, and end a ram that is stuck.

#include "reboot.h"
#include "bytecodedump26.h"
#include "fishbots.h"
#include "hidingprop26.h"
#include <format>
#include <map>
#include <string>

namespace Ram26
{
	struct FUse
	{
		int Index = -1;
		UObject* ASC = nullptr;
		int ASCIndex = -1;
		ULONGLONG WoundUpAt = 0;
		bool bLaunched = false;
	};

	inline std::map<UObject*, FUse> Uses; // by the running ability

	constexpr int LooseTagsOffset = 0xF10; // in the ability component: a map of tag to count

	inline void LogTags(void* Context)
	{
		struct FEntry { int Tag, Count, Next, Hash; };
		auto& Tags = *(TArray<FEntry>*)((uint8*)Context + LooseTagsOffset);
		std::string Text;

		for (int i = 0; i < Tags.Num() && i < 300; ++i)
		{
			auto& Entry = Tags.at(i);

			if (Entry.Tag <= 0 || Entry.Count <= 0 || Entry.Count > 50)
				continue;

			FName Name{};
			Name.ComparisonIndex.Value = Entry.Tag;
			auto Tag = Name.ToString();

			if (Tag.find('.') != std::string::npos)
				Text += " " + Tag;
		}

		LOG_INFO(LogDev, "Ram: tags:{}.", Text);
	}

	inline void Describe(UObject* ASC)
	{
		std::string Text;

		for (auto& Ability : HidingProp26::GetRunning(ASC, ""))
			Text += " " + Ability.Name;

		LOG_INFO(LogDev, "Ram: running:{}.", Text);
		void* Address = nullptr;

		if (!FishBots::RunGuarded(LogTags, ASC, &Address))
			LOG_WARN(LogDev, "Ram: the tags can't be read.");
	}

	inline bool IsRam(UObject* Ability)
	{
		static std::map<UObject*, bool> Known;
		auto Class = (UObject*)Ability->ClassPrivate;
		auto Found = Known.find(Class);

		if (Found == Known.end())
			Found = Known.emplace(Class, Class->GetName().starts_with("GA_Movement_RocketRam")).first;

		return Found->second;
	}

	// Server: something happens in an ability.
	inline void Watch(UObject* Ability, UFunction* Function)
	{
		if (Fortnite_Version != 26.30 || !IsRam(Ability))
			return;

		auto Event = Function->GetName();

		if (Event == "K2_ActivateAbility" || Event == "K2_ActivateAbilityFromEvent")
		{
			static FishBots::FnCall GetAvatar("/Script/GameplayAbilities.GameplayAbility.GetAvatarActorFromActorInfo");
			auto Pawn = GetAvatar.Reset().Call(Ability) ? GetAvatar.Get<UObject*>("ReturnValue", nullptr) : nullptr;
			auto ASC = Pawn && Pawn->GetName().starts_with("PlayerPawn_Athena") ? SelfTest::GetObjectProp(SelfTest::GetObjectProp(Pawn, "PlayerState"), "AbilitySystemComponent") : nullptr;

			if (!ASC)
				return;

			static FLogBudget Budget{ 10 };
			BytecodeDump26::DumpClass(Ability, true);

			if (Budget.Take())
				Describe(ASC);

			for (auto& Left : HidingProp26::GetRunning(ASC, "WitchBroom"))
			{
				if (!Left.Instances.empty())
					BytecodeDump26::DumpClass(Left.Instances[0], true);

				if (Left.Name.contains("Cooldown"))
					continue;

				for (auto Instance : Left.Instances)
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Instance);

				LOG_INFO(LogDev, "Ram: ended {}, which was still running.", Left.Name);
			}

			Uses[Ability] = { Ability->InternalIndex, ASC, ASC->InternalIndex };
			return;
		}

		auto Use = Uses.find(Ability);

		if (Use == Uses.end())
			return;

		if (Event == "K2_OnEndAbility")
			Uses.erase(Use);
		else if (Event == "OnWindUpPhaseComplete")
			Use->second.WoundUpAt = GetTickCount64();
		else if (Use->second.WoundUpAt && (Event.starts_with("OnSync") || Event.find("LaunchDirection") != std::string::npos))
			Use->second.bLaunched = true;
	}

	inline void Tick()
	{
		for (auto Use = Uses.begin(); Use != Uses.end();)
		{
			auto [Ability, State] = *Use;

			if (GetObjectByIndex(State.Index) != Ability || GetObjectByIndex(State.ASCIndex) != State.ASC)
			{
				Use = Uses.erase(Use);
				continue;
			}

			if (State.bLaunched || !State.WoundUpAt || GetTickCount64() - State.WoundUpAt < 2000)
			{
				++Use;
				continue;
			}

			Use = Uses.erase(Use); // before the end, which is an event too
			LOG_WARN(LogDev, "Ram: {} wound up but never launched, so we end it.", Ability->GetName());
			Describe(State.ASC);
			SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Ability);
			break; // the list may have changed
		}
	}
}
