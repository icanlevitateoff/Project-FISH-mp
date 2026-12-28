#pragma once

// 22.30 to 23.30: tactical sprint did nothing (no bar, no speed; FISH, 28 December). On 24.40 the ability set holds the sprint itself. On
// 22.30 it only holds a helper (GA_Athena_GrantTacticalSprint) that should hand the sprint out. It runs and ends, and nobody ever gets
// GA_Athena_TacticalSprint. So give it to players who are still without a few seconds later. Log lines start with "Sprint:".

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include "bytecodedump26.h"
#include <format>
#include <map>
#include <string>

namespace Sprint22
{
	struct FPlayer { int Index = -1; float Since = 0.f; int Checks = 0; };
	inline std::map<UObject*, FPlayer> Players; // by ability component, only compared

	inline bool HasSprint(UObject* ASC)
	{
		static int ContainerOffset = ASC->GetOffset("ActivatableAbilities", false);
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);

		if (ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1)
			return true; // Can't tell.

		int Size = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Ability = *(UObject**)((uint8*)Items.Data + (size_t)i * Size + AbilityOffset);

			if (Ability && Ability->GetName().find("GA_Athena_TacticalSprint") != std::string::npos)
				return true;
		}

		return false;
	}

	// Which sprint classes the game has loaded, and what the helper is supposed to do.
	inline void Describe()
	{
		static bool bDone = false;

		if (bDone || !ChunkedObjects)
			return;

		bDone = true;
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		std::string Names;

		for (int i = 0; BlueprintClass && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = GetObjectByIndex(i);

			if (!Object || Object->ClassPrivate != BlueprintClass)
				continue;

			auto Name = Object->GetName();

			if (Name.find("TacticalSprint") == std::string::npos)
				continue;

			Names += " " + Object->GetPathName();

			if (Name.find("GrantTacticalSprint") != std::string::npos)
				BytecodeDump26::DumpClass(((UClass*)Object)->CreateDefaultObject(), true);
		}

		LOG_INFO(LogDev, "Sprint: loaded classes:{}", Names.empty() ? " none" : Names);
	}

	inline std::string Stamina(UObject* ASC)
	{
		static int SetsOffset = ASC->GetOffset("SpawnedAttributes", false);
		std::string Text;

		if (SetsOffset == -1)
			return " unknown";

		auto& Sets = ASC->Get<TArray<UObject*>>(SetsOffset);

		for (int i = 0; i < Sets.Num(); ++i)
		{
			for (auto Name : { "Stamina", "MaxStamina", "StaminaRegenRate" })
			{
				int Offset = Sets.at(i) ? Sets.at(i)->GetOffset(Name, false) : -1;

				if (Offset != -1) // Behind the table pointer: the base and the current value.
					Text += std::format(" {} {:.2f}/{:.2f}", Name, *(float*)(__int64(Sets.at(i)) + Offset + 8), *(float*)(__int64(Sets.at(i)) + Offset + 12));
			}
		}

		return Text.empty() ? " no such attributes" : Text;
	}

	// About once a second for each player.
	inline void Tick(UObject* ASC, const std::string& Who, float Time)
	{
		if (!ASC || Fortnite_Version < 22.299 || Fortnite_Version > 23.301)
			return;

		auto& Player = Players[ASC];

		if (Player.Index != ASC->InternalIndex || Time < Player.Since)
			Player = { ASC->InternalIndex, Time, 0 };

		if (Time - Player.Since < 4.f + Player.Checks * 10.f || Player.Checks >= 3)
			return;

		++Player.Checks;
		bool bHad = HasSprint(ASC);

		if (!bHad)
		{
			Describe();
			static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			UClass* Class = nullptr;

			for (auto Path : { "/TacticalSprintGame/Gameplay/GA_Athena_TacticalSprint.GA_Athena_TacticalSprint_C", "/TacticalSprint/Gameplay/GA_Athena_TacticalSprint.GA_Athena_TacticalSprint_C" })
			{
				if (!Class)
					Class = LoadObject<UClass>(Path, BlueprintClass);
			}

			if (Class)
				((UAbilitySystemComponent*)ASC)->GiveAbilityEasy(Class);

			LOG_INFO(LogDev, "Sprint: {} had no tactical sprint, {}.", Who, !Class ? "and its class isn't there" : HasSprint(ASC) ? "given" : "and giving it didn't work");
		}

		LOG_INFO(LogDev, "Sprint: {} {} tactical sprint by itself, stamina:{}.", Who, bHad ? "has" : "didn't get", Stamina(ASC));
	}
}
