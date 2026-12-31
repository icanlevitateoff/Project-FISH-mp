#pragma once

// 28.00: what a boss's medallion does for whoever carries it: the shield slowly comes back, and everybody sees the carrier marked on the
// map. If the game doesn't start those effects itself, this does, and it takes them away once the medallion is gone.
// Log lines start with "Medallion:".

#include "reboot.h"
#include "bosses28.h"
#include "fishbots.h"
#include "slowheal28.h"
#include <map>
#include <string>
#include <vector>

namespace Medallion28
{
	struct FCarrier
	{
		int Index = -1; // of the ability system
		ULONGLONG Since = 0;
		std::vector<UObject*> Given; // the effects' default objects
		bool bDone = false;
	};

	inline std::map<UObject*, FCarrier> Carriers; // by ability system

	inline void Give(UObject* ASC, FCarrier& Carrier, const std::string& Name)
	{
		static FishBots::FnCall Apply("/Script/GameplayAbilities.AbilitySystemComponent.BP_ApplyGameplayEffectToSelf");
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");

		for (std::string Path : { "/TakedownMedallion/Gameplay/Abilities/ShieldRegen/GE_TDM_GrantShieldRegen", "/TakedownMedallion/Gameplay/Abilities/GE_TDM_GrantMarkHolder" })
		{
			auto Short = Path.substr(Path.rfind('/') + 1);
			auto Class = LoadObject<UClass>(Path + "." + Short + "_C", BlueprintClass);

			if (!Class)
			{
				LOG_WARN(LogDev, "Medallion: can't load {}.", Path);
				continue;
			}

			((UObject*)Class)->AddToRoot();
			Apply.Reset().Set<UObject*>("GameplayEffectClass", (UObject*)Class).Set<float>("Level", 1.f).Call(ASC);

			for (auto& There : SlowHeal28::GetEffects(ASC))
			{
				if (There.Definition->ClassPrivate == Class)
					Carrier.Given.push_back(There.Definition);
			}
		}

		LOG_INFO(LogDev, "Medallion: {} carries one, the game did nothing for it, so we gave {} of 2 effects.", Name, Carrier.Given.size());
	}

	inline void TickUnguarded()
	{
		static auto ControllerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ControllerClass);

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AFortPlayerControllerAthena*)Controllers.at(i);
			auto PlayerState = Controller ? Cast<AFortPlayerStateAthena>(Controller->GetPlayerState()) : nullptr;
			auto ASC = PlayerState ? (UObject*)PlayerState->GetAbilitySystemComponent() : nullptr;

			if (!ASC)
				continue;

			bool bCarries = Controller->GetPawn() && Bosses28::CountMedallions(Controller) > 0;
			auto Found = Carriers.find(ASC);

			if (Found != Carriers.end() && Found->second.Index != ASC->InternalIndex) // another one at the same address
			{
				Carriers.erase(Found);
				Found = Carriers.end();
			}

			if (!bCarries)
			{
				if (Found == Carriers.end())
					continue;

				for (auto Definition : Found->second.Given)
					SlowHeal28::RemoveEffect(ASC, Definition);

				LOG_INFO(LogDev, "Medallion: {} doesn't carry one anymore, took {} effects away.", Controller->GetName(), Found->second.Given.size());
				Carriers.erase(Found);
				continue;
			}

			auto& Carrier = Carriers[ASC];

			if (!Carrier.Since)
			{
				Carrier.Since = GetTickCount64();
				Carrier.Index = ASC->InternalIndex;
			}

			if (Carrier.bDone || GetTickCount64() - Carrier.Since < 2000) // the game goes first
				continue;

			Carrier.bDone = true;
			std::string Theirs;

			for (auto& Effect : SlowHeal28::GetEffects(ASC))
			{
				if (Effect.Text.find("_TDM_") != std::string::npos)
					Theirs += " " + Effect.Text;
			}

			if (Theirs.empty())
				Give(ASC, Carrier, Controller->GetName());
			else
				LOG_INFO(LogDev, "Medallion: {} carries one, the game gave:{}.", Controller->GetName(), Theirs);
		}

		Controllers.Free();
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;
		static bool bOff = std::string(GetCommandLineA()).find("-nocharacters") != std::string::npos;
		void* Address = nullptr;

		if (!Is2800() || bOff || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Medallion: caught a crash at 0x{:x}, so it's off now.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
