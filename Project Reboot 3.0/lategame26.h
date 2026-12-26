#pragma once

// 26.30: the "Lategame" switch. The old code for it needs the game mode's own storm places, which this version doesn't have. Here the
// match is made around one place: the storm starts small there, a short bus trip crosses it, and everybody gets a set of rare weapons,
// ammo, shields and materials. The size of the first circle, the trip and the amounts are our own numbers.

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

	struct FItem
	{
		UFortItemDefinition* Definition;
		int Count, LoadedAmmo;
	};

	inline std::vector<std::vector<FItem>> Kinds; // a few of each: assault rifles, shotguns, submachine guns, shields and meds

	inline std::mt19937& Rng()
	{
		static std::mt19937 Generator{ std::random_device{}() };
		return Generator;
	}

	inline void RollItems(int WorldLevel)
	{
		auto Began = GetTickCount64();
		std::string Text;

		for (auto& Parts : std::vector<std::vector<std::string>>{ { "assault" }, { "shotgun" }, { "smg", "pistol" }, { "shield", "medkit" } })
		{
			std::vector<FItem> Items;

			for (int i = 0; i < 4 && GetTickCount64() - Began < 1500; ++i)
			{
				auto Drops = Vending26::Pick(Parts, WorldLevel);

				for (auto& Drop : Drops)
				{
					if (!Drop.ItemEntry || !Drop->GetItemDefinition() || Vending26::IsAmmo(Drop))
						continue;

					((UObject*)Drop->GetItemDefinition())->AddToRoot();
					Items.push_back({ Drop->GetItemDefinition(), Drop->GetCount(), Drop->GetLoadedAmmo() });
					Text += " " + ((UObject*)Drop->GetItemDefinition())->GetName();
					break;
				}

				Vending26::Free(Drops);
			}

			Kinds.push_back(Items);
		}

		LOG_INFO(LogDev, "Lategame: rolled{} in {} ms.", Text, GetTickCount64() - Began);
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

		for (auto& Kind : Kinds)
		{
			if (Kind.empty())
				continue;

			auto& Item = Kind[Rng()() % Kind.size()];
			Inventory->AddItem(Item.Definition, nullptr, Item.Count, Item.LoadedAmmo);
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

		RollItems(GameState->GetWorldLevel());
		int Bots = 0;

		for (auto Bot : FishBots::AllBots)
		{
			if (Bot && Bot->IsAlive() && Bot->Inventory)
			{
				Give(Bot->Inventory, false);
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
