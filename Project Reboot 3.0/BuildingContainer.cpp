#include "BuildingContainer.h"
#include "FortPickup.h"
#include "FortLootPackage.h"
#include "FortGameModeAthena.h"
#include "gui.h"
#include "net26.h"
#include "bytecodedump26.h"
#include "fishbots.h"
#include "lootwatch11.h"
#include "botmatch.h"
#include <cmath>
#include <map>
#include <string>
#include <vector>

// 28.00 and 30.00: the loot group of a rare chest or a weapon case, or nothing to keep its own. Vaults and bunkers have both.
static std::string GetSpecialGroup(const std::string& ClassName, const std::string& Own)
{
	static std::map<std::string, std::string> Known; // by class and its own group
	auto Key = ClassName + " " + Own;

	if (auto Found = Known.find(Key); Found != Known.end())
		return Found->second;

	if (UsedLootTierTables.empty()) // nothing was rolled yet, so ask again next time
		return "";

	std::string Result, All;
	bool bCase = ClassName.find("WeaponCase") != std::string::npos;
	std::string Size = ClassName.find("Small") != std::string::npos ? "Small" : ClassName.find("Large") != std::string::npos ? "Large" : "Medium";
	std::vector<std::string> Groups;

	for (std::string Word : bCase ? std::vector<std::string>{ "WepModCase", "WeaponCase" } : std::vector<std::string>{ "Treasure_Rare" })
	{
		for (auto& Group : FindLootGroups(Word))
			Groups.push_back(Group);
	}

	for (auto& Group : Groups)
	{
		All += " " + Group;

		if (Group == Own)
			Result = Own;
	}

	for (auto& Group : Groups)
	{
		if (Result.empty() && (!bCase || Group.find(Size) != std::string::npos))
			Result = Group;
	}

	if (Result.empty() && !Groups.empty())
		Result = Groups[0];

	LOG_INFO(LogDev, "Vault chests: {} has the group {}, there are:{}. Using {}.", ClassName, Own, All.empty() ? " none" : All, Result.empty() ? "its own" : Result);
	return Known[Key] = Result;
}

bool ABuildingContainer::SpawnLoot(AFortPawn* Pawn)
{
	this->ForceNetUpdate();

	if (HasServerFixes())
		Net26::WakeForReplication(this, "container searched");

	auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
	// idk
   /* this->GetActorForwardVector() * this->GetLootSpawnLocation_Athena().X + this->GetActorRightVector() * this->GetLootSpawnLocation_Athena().Y + this->GetActorUpVector() * this->GetLootSpawnLocation_Athena().Z*/

	FVector LocationToSpawnLoot = this->GetActorLocation() + this->GetActorForwardVector() * this->GetLootSpawnLocation_Athena().X + this->GetActorRightVector() * this->GetLootSpawnLocation_Athena().Y + this->GetActorUpVector() * this->GetLootSpawnLocation_Athena().Z;

	auto SearchGroup = GetSearchLootTierGroup();
	auto ClassName = ((UObject*)this->ClassPrivate)->GetName();
	bool bWeaponCase = HasWeaponCases() && ClassName.find("WeaponCase") != std::string::npos;
	bool bRareChest = (HasWeaponCases() || std::abs(Fortnite_Version - 26.30) < 0.001) && ClassName.find("RareChest") != std::string::npos;

	// 27.11: bots "searched" walls, doors and parked cars, which have no loot group (27 December). Chests and ammo boxes without a
	// readable one get theirs from their name below.
	if (HasNewLoot())
	{
		std::string Group;
		bool bHasGroup = SearchGroup.ComparisonIndex.Value > 0 && BytecodeDump26::TryNameToString(&SearchGroup, &Group) && Group != "None";
		auto Name = this->GetName();

		if (!bHasGroup)
			SearchGroup = FName();

		if (!bHasGroup && !Name.contains("Chest") && !Name.contains("Ammo") && !bWeaponCase)
		{
			static FLogBudget Budget{ 30 };

			if (Budget.Take())
				LOG_INFO(LogInteraction, "Container {} has no loot group, so nothing comes out of it.", Name);

			return false;
		}

		// Season OG has no rare ammo boxes or chests, but some boxes come with the group for them and look like any other (FISH, 27 December).
		if (std::abs(Fortnite_Version - 27.11) < 0.001 && bHasGroup && Group.find("_Rare") != std::string::npos)
		{
			LOG_INFO(LogInteraction, "Container {} has the rare group {}, giving normal loot.", Name, Group);
			SearchGroup = UKismetStringLibrary::Conv_StringToName(Group.find("Ammo") != std::string::npos ? L"Loot_Ammo" : L"Loot_Treasure");
		}
	}

	auto RedirectedLootTier = GameMode->RedirectLootTier(SearchGroup);

	// 26.30: some containers came out with a garbage group. Fall back on what the container is.
	if (HasNewLoot() && (RedirectedLootTier.ComparisonIndex.Value <= 0 || !RedirectedLootTier.ToString().starts_with("Loot_")))
	{
		auto Name = this->GetName();
		const wchar_t* Fallback = Name.contains("Ammo") ? L"Loot_AthenaAmmoLarge" : L"Loot_AthenaTreasure";
		LOG_WARN(LogInteraction, "Container {} has loot group {} (redirected {}), using {}.", Name, SearchGroup.ToString(), RedirectedLootTier.ToString(), std::string(Fallback, Fallback + wcslen(Fallback)));
		RedirectedLootTier = UKismetStringLibrary::Conv_StringToName(Fallback);
	}

	if (HasWeaponCases() && (bWeaponCase || bRareChest))
	{
		std::string Own;

		if (SearchGroup.ComparisonIndex.Value <= 0 || !BytecodeDump26::TryNameToString(&SearchGroup, &Own))
			Own = "None";

		if (auto Special = GetSpecialGroup(ClassName, Own); !Special.empty())
			RedirectedLootTier = UKismetStringLibrary::Conv_StringToName(std::wstring(Special.begin(), Special.end()).c_str());
	}

	LOG_INFO(LogInteraction, "Container loot group {} -> {}", SearchGroup.ToString(), RedirectedLootTier.ToString());

	auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

	int Tier = -1;

	// The one tiers26.h picked, that players see.
	if (HasContainerTiers())
	{
		static int TierOffset = GetOffset("ReplicatedLootTier", false);

		if (TierOffset != -1 && Get<int>(TierOffset) > 0)
			Tier = Get<int>(TierOffset);
	}

	auto LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), Tier, bDebugPrintLooting);

	if (LootDrops.empty() && Tier != -1)
		LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), -1, bDebugPrintLooting);

	// Rare chests stand at fixed places on the map and use the loot group of the normal ones, and nothing here made theirs better.
	// So roll until there is an epic or legendary gun in it, the only ones they give (Fortnite wiki). A weapon case gives a rare one or
	// better (GameSkinny, Sports Illustrated).
	if (bRareChest || bWeaponCase)
	{
		int Least = bRareChest ? 3 : 2;

		auto HasRareGun = [&]() {
			for (auto& Drop : LootDrops)
			{
				auto Def = Drop.ItemEntry ? Drop.ItemEntry->GetItemDefinition() : nullptr;

				if (Def && FishBots::Brain::IsRealGun(Def) && FishBots::Brain::Classify(Def).Rarity >= Least)
					return true;
			}

			return false;
		};

		int Rolls = 1;

		for (; Rolls < 80 && !HasRareGun(); ++Rolls)
		{
			auto Better = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), Tier, bDebugPrintLooting);

			if (Better.empty())
				break;

			for (auto& Drop : LootDrops)
			{
				if (Drop.ItemEntry)
					FFortItemEntry::FreeItemEntry(Drop.ItemEntry);
			}

			LootDrops = std::move(Better);
		}

		LOG_INFO(LogDev, "Chest tiers: opened a {}, a good gun {} after {} rolls.", bRareChest ? "rare chest" : "weapon case", HasRareGun() ? "came" : "did NOT come", Rolls);
	}

	// LOG_INFO(LogInteraction, "LootDrops.size(): {}", LootDrops.size());

	// Chests and floor loot gave nothing in the match on 11.50 (FISH, 28 December). Roll again and log each step.
	if (LootDrops.empty() && HasOldLootFixes())
	{
		static FLogBudget Budget{ 5 };

		if (Budget.Take())
			LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), -1, true);
	}

	BotMatch::OnContainer((int)LootDrops.size());

	for (auto& lootDrop : LootDrops)
	{
		PickupCreateData CreateData;
		CreateData.bToss = true;
		// CreateData.PawnOwner = Pawn;
		CreateData.ItemEntry = lootDrop.ItemEntry;
		CreateData.SpawnLocation = LocationToSpawnLoot;
		CreateData.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
		CreateData.bRandomRotation = true;
		CreateData.bShouldFreeItemEntryWhenDeconstructed = true;

		auto Def = lootDrop.ItemEntry ? lootDrop.ItemEntry->GetItemDefinition() : nullptr;
		std::string DropName = Def ? Def->GetName() : "null";
		int DropCount = lootDrop.ItemEntry ? lootDrop.ItemEntry->GetCount() : 0;

		auto NewPickup = AFortPickup::SpawnPickup(CreateData);

		if (HasOldLootFixes())
			LootWatch11::Add(NewPickup);

		if (HasNewLoot() || HasOldLootFixes())
			LOG_INFO(LogInteraction, "Container drop: {} x{} at ({:.0f}, {:.0f}, {:.0f}), pickup {}", DropName, DropCount,
				LocationToSpawnLoot.X, LocationToSpawnLoot.Y, LocationToSpawnLoot.Z, NewPickup ? "spawned" : "FAILED");
	}

	if (HasNewLoot() || HasOldLootFixes())
		LOG_INFO(LogInteraction, "Container {}: {} drops from {}, tier {}.", this->GetName(), LootDrops.size(), RedirectedLootTier.ToString(), Tier);

	if (!this->IsDestroyed())
	{
		this->ForceNetUpdate();
		// a buncha other stuff
	}

	return true;
}