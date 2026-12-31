#pragma once

// 26.30, and 11.50 to 13.40: the loot tier of chests and ammo crates, which decides their look. Nothing set one here. All chests of this version are tier 0,
// ammo crates are tier 1. Rare chests are a class of their own at fixed places (their loot is in BuildingContainer.cpp). (-notiers)

#include "reboot.h"
#include "BuildingContainer.h"
#include "DataTableFunctionLibrary.h"
#include "fishbots.h"
#include "FortGameModeAthena.h"
#include "FortLootPackage.h"
#include "GameplayStatics.h"
#include "net26.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Tiers26
{
	inline std::string MeshOf(AActor* Container)
	{
		static int Part = Container->GetOffset("StaticMeshComponent", false);
		auto Component = Part == -1 ? nullptr : Container->Get<UObject*>(Part);

		if (!Component)
			return "?";

		static int Offset = Component->GetOffset("StaticMesh", false);
		auto Mesh = Offset == -1 ? nullptr : Component->Get<UObject*>(Offset);
		return Mesh ? Mesh->GetName() : "none";
	}

	// The looks a kind of container can have, by tier. One tier can have several, and the game picks among them by weight. On 11.50 tier 2
	// is the blue chest (TreasureChestLootTier3) and the big ammo box (Ammo_Box_Mark_II).
	inline void LogLooks(ABuildingContainer* Container)
	{
		static int Offset = Container->GetOffset("AlternateMeshes", false);
		static auto Tiers = FindObject<UStruct>(L"/Script/FortniteGame.TierMeshSets"), Sets = FindObject<UStruct>(L"/Script/FortniteGame.MeshSet");
		static int TierOffset = FindOffsetStruct("/Script/FortniteGame.TierMeshSets", "Tier", false), SetsOffset = FindOffsetStruct("/Script/FortniteGame.TierMeshSets", "MeshSets", false);
		static int MeshOffset = FindOffsetStruct("/Script/FortniteGame.MeshSet", "BaseMesh", false), WeightOffset = FindOffsetStruct("/Script/FortniteGame.MeshSet", "Weight", false);
		auto Name = ((UObject*)Container->ClassPrivate)->GetName();
		std::string Text;

		if (Offset == -1 || !Tiers || !Sets || TierOffset == -1 || SetsOffset == -1 || MeshOffset == -1)
		{
			LOG_INFO(LogDev, "Chest tiers: can't read the looks of {} (list {}, tier {}, sets {}, mesh {}).", Name, Offset, TierOffset, SetsOffset, MeshOffset);
			return;
		}

		auto& List = Container->Get<TArray<uint8>>(Offset);

		for (int i = 0; i < List.Num() && i < 20; ++i)
		{
			auto Tier = (uint8*)List.Data + (size_t)i * Tiers->GetPropertiesSize();
			auto& Meshes = *(TArray<uint8>*)(Tier + SetsOffset);
			Text += std::format(" [tier {}:", *(int*)(Tier + TierOffset));

			for (int m = 0; m < Meshes.Num() && m < 10; ++m)
			{
				auto Set = (uint8*)Meshes.Data + (size_t)m * Sets->GetPropertiesSize();
				auto Mesh = *(UObject**)(Set + MeshOffset);
				Text += std::format(" {} weight {:.2f}", Mesh ? Mesh->GetName() : "none", WeightOffset != -1 ? *(float*)(Set + WeightOffset) : -1.f);
			}

			Text += "]";
		}

		LOG_INFO(LogDev, "Chest tiers: {} can look like:{}.", Name, Text.empty() ? " only itself" : Text);
	}

	// Any container can turn into a better one: it has a list of chances (PotentialRandomUpgrades), and the first that comes true gives it
	// another loot group, whose tier changes its look. That's how the game makes blue chests and big ammo boxes, but nothing rolled it here
	// (0 of 647 and 0 of 934 on 11.50, 30 December). True if this one turned into one; Group is its loot group from then on.
	inline bool Upgrade(ABuildingContainer* Container, bool bAmmo, FName& Group)
	{
		static int ListOffset = Container->GetOffset("PotentialRandomUpgrades", false), ChosenOffset = Container->GetOffset("ChosenRandomUpgrade", false);
		static int GroupOffset = Container->GetOffset("SearchLootTierGroup", false);
		static auto Struct = FindObject<UStruct>(L"/Script/FortniteGame.RandomUpgradeData");
		static int ChanceOffset = FindOffsetStruct("/Script/FortniteGame.RandomUpgradeData", "ChanceToApplyPerContainer", false);
		static int AppliedOffset = FindOffsetStruct("/Script/FortniteGame.RandomUpgradeData", "LootTierGroupIfApplied", false);
		static const size_t NameSize = AreNamesFourBytes() ? 4 : sizeof(FName);
		static bool bLogged[2] = {};
		bool bLog = !bLogged[bAmmo];
		bLogged[bAmmo] = true;

		if (GroupOffset == -1)
			return false;

		int Num = 0, Chosen = -1;
		FName Applied{};
		bool bReadable = ListOffset != -1 && Struct && ChanceOffset != -1 && AppliedOffset != -1;

		if (bLog)
			LOG_INFO(LogDev, "Chest tiers: upgrades of {}: list {}, chosen {}, size {}, chance {}, group {}.", bAmmo ? "ammo boxes" : "chests", ListOffset, ChosenOffset,
				Struct ? Struct->GetPropertiesSize() : -1, ChanceOffset, AppliedOffset);

		if (bReadable)
		{
			auto& List = Container->Get<TArray<uint8>>(ListOffset);
			Num = List.Data && List.Num() > 0 && List.Num() < 20 ? List.Num() : 0;

			for (int i = 0; i < Num && (Chosen == -1 || bLog); ++i)
			{
				auto One = (uint8*)List.Data + (size_t)i * Struct->GetPropertiesSize();
				float Value = *(float*)(One + ChanceOffset);
				bool bRow = false;

				// A plain number, or one that names a row of a table.
				if (AppliedOffset - ChanceOffset >= 24 || AppliedOffset < ChanceOffset && Struct->GetPropertiesSize() - ChanceOffset >= 24)
					Value = UDataTableFunctionLibrary::EvaluateScalableFloat(One + ChanceOffset, &bRow);

				if (Value >= 1.f) // It's in percent: 2 for blue chests and 10 for big ammo boxes on 12.61, where all of them turned (31 December).
					Value /= 100.f;

				FName Name{};
				memcpy(&Name, One + AppliedOffset, NameSize);

				if (bLog)
					LOG_INFO(LogDev, "Chest tiers: a chance of {:.4f}{} for {}.", Value, bRow ? " (from a table)" : "", Name.ToString());

				if (Chosen == -1 && Name.IsValid() && FishBots::RandomRange(0.f, 1.f) < Value)
				{
					Chosen = i;
					Applied = Name;
				}
			}
		}

		// No list: 10% of the ammo boxes is from the wiki. For chests no source gives a number, so 2% is what 12.61's own files say.
		if (Num == 0 && UsesGameBots() && FishBots::RandomRange(0.f, 1.f) < (bAmmo ? 0.1f : 0.02f))
		{
			Chosen = 0;
			Applied = UKismetStringLibrary::Conv_StringToName(bAmmo ? L"Loot_ApolloAmmoBox_Rare" : L"Loot_ApolloTreasure_Rare");
		}

		if (Chosen == -1)
			return false;

		int Tier = PickContainerTier(Applied);

		if (Tier <= 0)
			return false; // This version has no such loot.

		memcpy((uint8*)Container + GroupOffset, &Applied, NameSize);

		if (ChosenOffset != -1 && Num > 0)
			Container->Get<int>(ChosenOffset) = Chosen;

		Group = Applied;
		return true;
	}

	// Where they are and what they ask for.
	inline void LogRareChests()
	{
		static std::map<AActor*, int> Seen;
		static ULONGLONG Next = 0;
		static FLogBudget Budget{ 40 };
		static auto Class = FindObject<UClass>(L"/Game/Building/ActorBlueprints/Containers/AlwaysSpawn_RareChest.AlwaysSpawn_RareChest_C");

		if (GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 15000;

		if (!Class && !(Class = FindObject<UClass>(L"/Game/Building/ActorBlueprints/Containers/AlwaysSpawn_RareChest.AlwaysSpawn_RareChest_C")))
			return;

		auto Chests = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

		for (int i = 0; i < Chests.Num(); ++i)
		{
			auto Chest = (ABuildingContainer*)Chests.at(i);

			if (!Chest || !Seen.emplace(Chest, i).second || !Budget.Take())
				continue;

			static int KeyOffset = Chest->GetOffset("ContainerLootTierKey", false);
			FName Key{};

			if (KeyOffset != -1)
				memcpy(&Key, (uint8*)Chest + KeyOffset, 4); // names are 4 bytes in this exe

			auto At = Chest->GetActorLocation();
			LOG_INFO(LogDev, "Chest tiers: a rare chest at {:.0f} {:.0f} {:.0f}, group {}, key {}, mesh {}{}.", (double)At.X, (double)At.Y, (double)At.Z,
				Chest->GetSearchLootTierGroup().ToString(), Key.ToString(), MeshOf(Chest), Chest->IsAlreadySearched() ? ", already opened" : "");
		}

		Chests.Free();
	}

	inline void TickUnguarded()
	{
		// Containers that look different with their tier, which players are only told of when they come near.
		struct FUntold { AActor* Actor; int Index; };
		static std::vector<FUntold> Untold;
		static int Looks[2] = { -1, -1 }; // 1: the tier changes the look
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
		LogRareChests();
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
				static bool bLooks[2] = {};

				if (!bLooks[c])
				{
					bLooks[c] = true;
					LogLooks(Container);

					if (c == 1 || !Classes[1])
						LogContainerGroups();
				}

				static int Offset = Container->GetOffset("ReplicatedLootTier", false);

				if (Offset == -1 || Container->IsAlreadySearched() || Container->Get<int>(Offset) > 0)
					continue;

				FName Group = Container->GetSearchLootTierGroup();
				bool bUpgraded = Upgrade(Container, c == 1, Group);
				int Tier = PickContainerTier(bUpgraded ? Group : GameMode->RedirectLootTier(Group));
				++Picked[std::string(Paths[c]) + (bUpgraded ? " rare" : "")][Tier];
				bNew = true;

				if (Tier <= 0)
					continue;

				Container->Get<int>(Offset) = Tier;

				// Its body can have another shape too.
				static auto OnRep = FindObject<UFunction>(L"/Script/FortniteGame.BuildingContainer.OnRep_LootTier");

				if (OnRep && bUpgraded)
				{
					static bool bShown[2] = {};
					auto Before = MeshOf(Container);
					Container->ProcessEvent(OnRep);

					if (!bShown[c])
						LOG_INFO(LogDev, "Chest tiers: a rare one turns {} from {} into {}, tier {}, loot group {}.", Paths[c], Before, MeshOf(Container), Tier, Group.ToString());

					bShown[c] = true;
				}
				else if (OnRep && Looks[c] == -1)
				{
					auto Before = MeshOf(Container);
					Container->ProcessEvent(OnRep);
					auto After = MeshOf(Container);
					Looks[c] = Before != After;
					LOG_INFO(LogDev, "Chest tiers: tier {} turns {} from {} into {}.", Tier, Paths[c], Before, After);
				}
				else if (OnRep && Looks[c] == 1)
					Container->ProcessEvent(OnRep);

				if (Looks[c] == 1 || bUpgraded)
					Untold.push_back({ Container, Container->InternalIndex });
			}

			Containers.Free();
		}

		if (!Untold.empty())
		{
			auto Players = Vehicles26::GetPlayerLocations();
			int Told = 0;

			std::erase_if(Untold, [&](const FUntold& One) {
				auto Item = GetItemByIndex(One.Index);

				if (!Item || Item->Object != One.Actor || One.Actor->IsActorBeingDestroyed())
					return true;

				if (Told >= 25)
					return false;

				auto At = One.Actor->GetActorLocation();

				if (std::none_of(Players.begin(), Players.end(), [&](const FVector& Player) { return Vehicles26::Distance(At, Player) < 15000; }))
					return false;

				++Told;
				Net26::WakeForReplication(One.Actor, "container searched");
				return true;
			});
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
		static bool bOff = !HasContainerTiers() || std::string(GetCommandLineA()).find("-notiers") != std::string::npos;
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
