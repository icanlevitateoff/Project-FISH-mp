#pragma once

// 26.30: rare chests and big ammo crates. They are the normal ones with a higher loot tier, which the server picks for each and which
// decides both the look and the loot. Nothing picked one here, so all of them looked and paid like the lowest. (-notiers turns it off.)

#include "reboot.h"
#include "BuildingContainer.h"
#include "fishbots.h"
#include "FortGameModeAthena.h"
#include "FortLootPackage.h"
#include "GameplayStatics.h"
#include "net26.h"
#include <cmath>
#include <format>
#include <map>
#include <string>
#include <unordered_map>

namespace Tiers26
{
	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0, NextLog = 0;
		static std::unordered_map<AActor*, int> Done; // and their places in the list of all objects, as addresses get used again
		static std::map<std::string, std::map<int, int>> Picked;
		static UClass* Classes[2] = {};
		static bool bNew = false;
		auto Time = GetTickCount64();
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());

		if (Time < Next || UsedLootTierTables.empty() || !GameMode)
			return;

		Next = Time + 1500;
		const char* Paths[2] = { "Tiered_Chest_Athena", "Tiered_Ammo_Athena" };

		if (!Classes[0] || !Classes[1])
		{
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());
			UObject* Last = nullptr;

			for (int i = 0; i < All.Num(); ++i)
			{
				auto Class = All.at(i) ? (UObject*)All.at(i)->ClassPrivate : nullptr;

				if (!Class || Class == Last)
					continue;

				Last = Class;

				for (int c = 0; c < 2; ++c)
				{
					if (!Classes[c] && Class->GetName() == std::string(Paths[c]) + "_C")
						Classes[c] = (UClass*)Class;
				}
			}

			All.Free();
		}

		for (int c = 0; c < 2; ++c)
		{
			auto Class = Classes[c];

			if (!Class)
				continue;

			auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Containers.Num(); ++i)
			{
				auto Container = (ABuildingContainer*)Containers.at(i);

				if (!Container)
					continue;

				auto [Found, bFirst] = Done.try_emplace(Container, Container->InternalIndex);

				if (!bFirst && Found->second == Container->InternalIndex)
					continue;

				Found->second = Container->InternalIndex;
				static int Offset = Container->GetOffset("ReplicatedLootTier", false);

				if (Offset == -1 || Container->IsAlreadySearched() || Container->Get<int>(Offset) > 0)
					continue;

				int Tier = PickContainerTier(GameMode->RedirectLootTier(Container->GetSearchLootTierGroup()));
				++Picked[Paths[c]][Tier];
				bNew = true;

				if (Tier <= 0)
					continue;

				Container->Get<int>(Offset) = Tier;

				// Its body can have another shape too.
				static auto OnRep = FindObject<UFunction>(L"/Script/FortniteGame.BuildingContainer.OnRep_LootTier");

				if (OnRep && Tier > 1)
					Container->ProcessEvent(OnRep);

				if (Tier > 1) // the first one is what players see anyway
					Net26::WakeForReplication(Container, "container searched");
			}

			Containers.Free();
		}

		if (bNew && Time > NextLog)
		{
			NextLog = Time + 30000;
			bNew = false;
			std::string Text;

			for (auto& [Name, Tiers] : Picked)
			{
				Text += " " + Name;

				for (auto& [Tier, Count] : Tiers)
					Text += std::format(" [tier {}: {}]", Tier, Count);
			}

			LOG_INFO(LogDev, "Chest tiers:{}.", Text);
		}
	}

	inline void Tick()
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-notiers") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Chest tiers: caught a crash at exe+0x{:x}, so they stay normal this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
