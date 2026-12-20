#include "BuildingContainer.h"
#include "FortPickup.h"
#include "FortLootPackage.h"
#include "FortGameModeAthena.h"
#include "gui.h"
#include "net26.h"

bool ABuildingContainer::SpawnLoot(AFortPawn* Pawn)
{
	if (!Pawn)
		return false;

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
	if (RedirectedLootTier.ComparisonIndex.Value <= 0 || !RedirectedLootTier.ToString().starts_with("Loot_"))
	{
		auto Name = this->GetName();
		const wchar_t* Fallback = Name.contains("Ammo") ? L"Loot_AthenaAmmoLarge" : L"Loot_AthenaTreasure";
		LOG_WARN(LogInteraction, "Container {} has loot group {} (redirected {}), using {}.", Name, SearchGroup.ToString(), RedirectedLootTier.ToString(), std::string(Fallback, Fallback + wcslen(Fallback)));
		RedirectedLootTier = UKismetStringLibrary::Conv_StringToName(Fallback);
	}

	LOG_INFO(LogInteraction, "Container loot group {} -> {}", SearchGroup.ToString(), RedirectedLootTier.ToString());

	auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

	auto LootDrops = PickLootDrops(RedirectedLootTier, GameState->GetWorldLevel(), -1, bDebugPrintLooting);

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
		LOG_INFO(LogInteraction, "Container {}: {} drops from {}.", this->GetName(), LootDrops.size(), RedirectedLootTier.ToString());

	if (!this->IsDestroyed())
	{
		this->ForceNetUpdate();
		// a buncha other stuff
	}

	return true;
}