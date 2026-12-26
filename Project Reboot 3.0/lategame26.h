#pragma once

// 26.30: the "Lategame" switch. The old code for it needs the game mode's own storm places, which this version doesn't have. Here the
// match is made around one place: the storm starts small there, a short bus trip crosses it, and everybody gets the same five
// items, ammo and materials. The size of the first circle, the trip and the amounts of ammo are our own numbers.

#include "reboot.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "FortInventory.h"
#include "FortLootPackage.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawn.h"
#include "globals.h"
#include "storm26.h"
#include "vending26.h"
#include <cmath>
#include <random>
#include <string>
#include <vector>

namespace Lategame26
{
	constexpr float FirstCircle = 35000.f; // cm: the storm starts at the first circle of the map's list that is no bigger
	constexpr float BusSpeed = 2500.f, BusHeight = 22000.f, TillDrop = 5.f, TillDropEnd = 20.f, TillEnd = 21.f;

	inline bool bOn = false; // this match

	struct FSlot
	{
		std::vector<std::string> Paths; // the first that is there, or the one with Name in the name players see
		std::string Name;
		std::vector<std::string> Instead; // rolled from chest loot when none is there
		UFortItemDefinition* Definition = nullptr;
		int Count = 1; // 0: a full stack
	};

	// FISH's choice (26 December). The names of the files don't say what players call them, so the log has both.
	inline std::vector<FSlot> Loadout = {
		{ { "/Game/Athena/Items/Weapons/WID_Shotgun_Charge_Athena_UR_Ore_T03.WID_Shotgun_Charge_Athena_UR_Ore_T03" }, "Kit", { "shotgun" } },
		{ { "/MusterCoreWeapons/Items/Weapons/Exotics/WID_Athena_SMG_Slap_X.WID_Athena_SMG_Slap_X" }, "Run", { "smg" } },
		{ { "/RadicalWeaponsGameplay/Weapons/RadicalCoreAR/BossWID/WID_Assault_Radical_CoreAR_Athena_UR_CloneBoss.WID_Assault_Radical_CoreAR_Athena_UR_CloneBoss",
			"/RadicalWeaponsGameplay/Weapons/RadicalCoreAR/BossWID/WID_Assault_Radical_CoreAR_Athena_UR_HeartBoss.WID_Assault_Radical_CoreAR_Athena_UR_HeartBoss" }, "Dealer", { "assault" } },
		{ { "/Game/Athena/Items/Weapons/WID_Sniper_Suppressed_Scope_Athena_SR_Ore_T03.WID_Sniper_Suppressed_Scope_Athena_SR_Ore_T03" }, "Suppressed", { "sniper" } },
		{ { "/Game/Athena/Items/Consumables/PurpleStuff/Athena_PurpleStuff.Athena_PurpleStuff" }, "Slurp", { "shield" }, nullptr, 0 },
	};

	inline std::mt19937& Rng()
	{
		static std::mt19937 Generator{ std::random_device{}() };
		return Generator;
	}

	inline void LoadItems(int WorldLevel)
	{
		static auto ItemClass = FindObject<UClass>(L"/Script/FortniteGame.FortWorldItemDefinition");

		for (auto& Slot : Loadout)
		{
			for (auto& Path : Slot.Paths)
			{
				auto Definition = (UObject*)LoadObject(Path, ItemClass);

				if (!Definition)
				{
					LOG_WARN(LogDev, "Lategame: {} isn't there.", Path);
					continue;
				}

				Definition->AddToRoot();
				auto Wide = Vending26::GetTitle(Definition);
				std::string Title(Wide.begin(), Wide.end());
				LOG_INFO(LogDev, "Lategame: {} is \"{}\".", Definition->GetName(), Title);

				if (!Slot.Definition || Title.find(Slot.Name) != std::string::npos)
					Slot.Definition = (UFortItemDefinition*)Definition;
			}

			if (!Slot.Definition)
			{
				auto Drops = Vending26::Pick(Slot.Instead, WorldLevel);

				for (auto& Drop : Drops)
				{
					if (!Slot.Definition && Drop.ItemEntry && Drop->GetItemDefinition() && !Vending26::IsAmmo(Drop))
						Slot.Definition = Drop->GetItemDefinition();
				}

				Vending26::Free(Drops);

				if (Slot.Definition)
					((UObject*)Slot.Definition)->AddToRoot();
			}

			if (Slot.Definition && Slot.Count == 0)
				Slot.Count = (std::max)((int)Slot.Definition->GetMaxStackSize(), 1);

			LOG_INFO(LogDev, "Lategame: gives {} x{}.", Slot.Definition ? ((UObject*)Slot.Definition)->GetName() : "nothing", Slot.Count);
		}
	}

	inline void Give(AFortInventory* Inventory, bool bPlayer)
	{
		static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");

		if (!Inventory)
			return;

		// What they picked up in the lobby would fill the slots.
		std::vector<FGuid> Old;
		auto& Items = Inventory->GetItemList().GetItemInstances();

		for (int i = 0; bPlayer && i < Items.Num(); ++i)
		{
			auto Definition = Items.at(i) ? (UObject*)Items.at(i)->GetItemEntry()->GetItemDefinition() : nullptr;

			if (Definition && (RangedClass && Definition->IsA(RangedClass) || Definition->GetPathName().find("/Consumables/") != std::string::npos))
				Old.push_back(Items.at(i)->GetItemEntry()->GetItemGuid());
		}

		for (auto& Guid : Old)
			Inventory->RemoveItem(Guid, nullptr, 0, true, true);

		for (auto& Slot : Loadout)
		{
			if (Slot.Definition)
				Inventory->AddItem(Slot.Definition, nullptr, Slot.Count);
		}

		struct FStack { const char* Path; int Count; };

		for (auto& Stack : { FStack{ "/Game/Items/ResourcePickups/WoodItemData.WoodItemData", 500 }, FStack{ "/Game/Items/ResourcePickups/StoneItemData.StoneItemData", 500 },
			FStack{ "/Game/Items/ResourcePickups/MetalItemData.MetalItemData", 500 }, FStack{ "/Game/Athena/Items/Ammo/AthenaAmmoDataShells.AthenaAmmoDataShells", 60 },
			FStack{ "/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsMedium.AthenaAmmoDataBulletsMedium", 240 }, FStack{ "/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsLight.AthenaAmmoDataBulletsLight", 300 },
			FStack{ "/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsHeavy.AthenaAmmoDataBulletsHeavy", 30 } })
		{
			if (auto Definition = FindObject<UFortItemDefinition>(std::string(Stack.Path)))
				Inventory->AddItem(Definition, nullptr, Stack.Count);
		}

		Inventory->Update();
	}

	// The bus is about to start. False when the switch is off.
	inline bool Begin(AFortGameStateAthena* GameState, FVector& BusStart, double& Heading)
	{
		if (!Globals::bLateGame.load() || !RvaOnBuild(26.30, 1))
			return false;

		// The bots' scouts know where the chests are, so where there is land. Finish what they have.
		if (!FishBots::Drop::bDone)
			FishBots::Drop::Tick(EAthenaGamePhase::Aircraft, FishBots::Now());

		auto& Places = FishBots::Drop::Places;
		auto& Chests = FishBots::Drop::Chests;
		FVector Center(0, 0, 0);
		std::string Name = "the middle of the map";

		if (!Places.empty())
		{
			auto& Place = Places[Rng()() % Places.size()];
			Center = FVector(Place.Center.X, Place.Center.Y, 0);
			Name = Place.Name;
		}

		Storm26::PlanPhases(GameState, &Center, FirstCircle);
		Storm26::bStartNow = true;
		double Reach = Storm26::Phases[Storm26::FirstPhase].Radius;
		Reach = (std::max)(Reach, 8000.0);

		// Bots choose from these places. They need at least five, so spread some over the circle.
		std::vector<FVector> Near;

		for (auto& Chest : Chests)
		{
			if (std::hypot(Chest.X - Center.X, Chest.Y - Center.Y) < Reach)
				Near.push_back(Chest);
		}

		if (Near.size() >= 5)
		{
			Chests = Near;
			Places.clear();

			for (int i = 0; i < 6; ++i)
			{
				auto& Spot = Near[Rng()() % Near.size()];
				Places.push_back({ "lategame spot " + std::to_string(i + 1), Spot, 1 });
			}
		}

		// Straight across the middle while the doors are open.
		Heading = std::uniform_real_distribution<double>(0.0, 360.0)(Rng());
		double Rad = Heading * 3.14159265358979 / 180.0, Before = BusSpeed * (TillDrop + TillDropEnd) / 2.0;
		BusStart = FVector(Center.X - std::cos(Rad) * Before, Center.Y - std::sin(Rad) * Before, BusHeight);

		LoadItems(GameState->GetWorldLevel());
		int Bots = 0;

		for (auto Bot : FishBots::AllBots)
		{
			if (Bot && Bot->IsAlive() && Bot->Inventory)
			{
				Give(Bot->Inventory, false);
				Bot->Mind.Skill.MaxRarity = 5; // all bots may have the best here, weak ones too (FISH)
				++Bots;
			}
		}

		bOn = true;
		LOG_INFO(LogDev, "Lategame: around {} ({:.0f} {:.0f}), storm starts at phase {}, {} chests in reach, {} bots got their items.", Name, (double)Center.X, (double)Center.Y,
			Storm26::FirstPhase, Near.size(), Bots);
		return true;
	}

	// A player jumped off the bus.
	inline void OnJump(AFortPlayerControllerAthena* Controller, AFortPlayerPawn* Pawn)
	{
		if (!bOn || !Pawn)
			return;

		Give(Controller->GetWorldInventory(), true);
		Pawn->SetHealth(100);
		Pawn->SetShield(100);
		LOG_INFO(LogDev, "Lategame: {} got their items.", Controller->GetName());
	}
}
