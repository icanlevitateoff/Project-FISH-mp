#pragma once

// 26.30 came with Fortnitemares 2023 (10 October to 3 November), and its loot tables and map always hold it. FISH wants it as a switch
// that's off by default (31 December): the checkbox next to "Play Event", or -fortnitemares. Off means: no Wood Stake Shotgun, Pumpkin
// Launcher, Witch Broom, Vampiric Blade or sweets in any loot, no candy buckets and quest props, and no Kado Thorne from the event. Set it
// before the first player joins, because the loot of the match is laid out then. Log lines start with "Fortnitemares:".

#include "reboot.h"
#include "GameplayStatics.h"
#include "UObjectArray.h"
#include <map>
#include <string>
#include <vector>

namespace Fortnitemares26
{
	inline bool bOn = std::string(GetCommandLineA()).find("-fortnitemares") != std::string::npos;

	inline bool IsSupported()
	{
		return std::abs(Fortnite_Version - 26.30) < 0.001;
	}

	inline bool IsHidden()
	{
		return IsSupported() && !bOn;
	}

	// The name of an item, of its asset, or of a loot package.
	inline bool IsPartOfIt(const std::string& Name)
	{
		for (auto Part : { "VampireStake", "Vampire_Katana", "VampireKatana", "Launcher_Pumpkin", "Launcher.Pumpkin", "WitchBroom", "Candy", "PepperMint", "HopDrop", "Hopdrop", "JellyBean", "SpookyMist", ".FNM" })
		{
			if (Name.find(Part) != std::string::npos)
				return true;
		}

		return false;
	}

	// Takes the buckets and props off the map. Pieces of map load around the players, so this goes on during the match.
	inline void Tick()
	{
		static ULONGLONG Next = 0;
		static int Removed = 0;
		static bool bLogged = false;

		if (!IsSupported() || !Globals::bStartedListening || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 2000;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "Fortnitemares: {}.", bOn ? "on" : "off, so its loot, candy buckets and boss are left out");
		}

		if (bOn)
			return;

		static const std::vector<std::string> Paths = {
			"/Game/Building/ActorBlueprints/Containers/Halloween/Candy_Bucket_01_Container_Athena_NoSearch.Candy_Bucket_01_Container_Athena_NoSearch_C",
			"/Game/Building/ActorBlueprints/Containers/Halloween/Candy_Bucket_02_Container_Athena_NoSearch.Candy_Bucket_02_Container_Athena_NoSearch_C",
			"/Game/Building/ActorBlueprints/Containers/Halloween/Candy_Bucket_03_Container_Athena_NoSearch.Candy_Bucket_03_Container_Athena_NoSearch_C",
			"/BattlePassS26_Quests/Items/QuestActors/PointingGhost/Prop_Athena_BuriedChest_FNM_Dirt.Prop_Athena_BuriedChest_FNM_Dirt_C",
			"/BattlePassS26_Quests/Items/QuestActors/PointingGhost/B_Athena_BuriedChest_Chest_FNM.B_Athena_BuriedChest_Chest_FNM_C",
			"/BattlePassS26_Quests/Items/QuestActors/Fortnitemares/Asteria_Zombie_StreetSign_A.Asteria_Zombie_StreetSign_A_C",
		};

		int Now = 0;

		for (auto& Path : Paths)
		{
			auto Class = FindObject<UClass>(Path); // comes with the first piece of map that has one

			if (!Class)
				continue;

			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Actors.Num(); ++i)
			{
				if (!Actors.at(i) || Actors.at(i)->IsActorBeingDestroyed())
					continue;

				Actors.at(i)->K2_DestroyActor();
				++Now;
			}

			Actors.Free();
		}

		static FLogBudget Budget{ 6 };
		Removed += Now;

		if (Now && Budget.Take())
			LOG_INFO(LogDev, "Fortnitemares: took {} candy buckets and props off the map, {} in all.", Now, Removed);
	}
}
