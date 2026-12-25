#include "BuildingContainer.h"
#include "FortPickup.h"
#include "FortLootPackage.h"
#include "FortGameModeAthena.h"
#include "gui.h"
#include "net26.h"
#include <cmath>

bool ABuildingContainer::SpawnLoot(AFortPawn* Pawn)
{
	this->ForceNetUpdate();

	if (Fortnite_Version >= 26)
		Net26::WakeForReplication(this, "container searched");

	auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
	// idk
   /* this->GetActorForwardVector() * this->GetLootSpawnLocation_Athena().X + this->GetActorRightVector() * this->GetLootSpawnLocation_Athena().Y + this->GetActorUpVector() * this->GetLootSpawnLocation_Athena().Z*/

	FVector LocationToSpawnLoot = this->GetActorLocation() + this->GetActorForwardVector() * this->GetLootSpawnLocation_Athena().X + this->GetActorRightVector() * this->GetLootSpawnLocation_Athena().Y + this->GetActorUpVector() * this->GetLootSpawnLocation_Athena().Z;

	auto SearchGroup = GetSearchLootTierGroup();
	auto RedirectedLootTier = GameMode->RedirectLootTier(SearchGroup);

	// 26.30: some containers came out with a garbage group. Fall back on what the container is.
	if (Fortnite_Version >= 26 && (RedirectedLootTier.ComparisonIndex.Value <= 0 || !RedirectedLootTier.ToString().starts_with("Loot_")))
	{
		auto Name = this->GetName();
		const wchar_t* Fallback = Name.contains("Ammo") ? L"Loot_AthenaAmmoLarge" : L"Loot_AthenaTreasure";
		LOG_WARN(LogInteraction, "Container {} has loot group {} (redirected {}), using {}.", Name, SearchGroup.ToString(), RedirectedLootTier.ToString(), std::string(Fallback, Fallback + wcslen(Fallback)));
		RedirectedLootTier = UKismetStringLibrary::Conv_StringToName(Fallback);
	}

	LOG_INFO(LogInteraction, "Container loot group {} -> {}", SearchGroup.ToString(), RedirectedLootTier.ToString());

	auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

	int Tier = -1;

	// The one tiers26.h picked, that players see.
	if (std::abs(Fortnite_Version - 26.30) < 0.001)
	{
		static int TierOffset = GetOffset("ReplicatedLootTier", false);

		if (TierOffset != -1 && Get<int>(TierOffset) > 0)
			Tier = Get<int>(TierOffset);
	}

	auto LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), Tier, bDebugPrintLooting);

	if (LootDrops.empty() && Tier != -1)
		LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), -1, bDebugPrintLooting);

	// LOG_INFO(LogInteraction, "LootDrops.size(): {}", LootDrops.size());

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

		if (Fortnite_Version >= 26)
			LOG_INFO(LogInteraction, "Container drop: {} x{} at ({:.0f}, {:.0f}, {:.0f}), pickup {}", DropName, DropCount,
				LocationToSpawnLoot.X, LocationToSpawnLoot.Y, LocationToSpawnLoot.Z, NewPickup ? "spawned" : "FAILED");
	}

	if (Fortnite_Version >= 26)
		LOG_INFO(LogInteraction, "Container {}: {} drops from {}, tier {}.", this->GetName(), LootDrops.size(), RedirectedLootTier.ToString(), Tier);

	if (!this->IsDestroyed())
	{
		this->ForceNetUpdate();
		// a buncha other stuff
	}

	return true;
}