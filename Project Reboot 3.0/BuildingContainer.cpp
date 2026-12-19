#include "BuildingContainer.h"
#include "FortPickup.h"
#include "FortLootPackage.h"
#include "FortGameModeAthena.h"
#include "gui.h"

bool ABuildingContainer::SpawnLoot(AFortPawn* Pawn)
{
	if (!Pawn)
		return false;

	this->ForceNetUpdate();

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

		auto NewPickup = AFortPickup::SpawnPickup(CreateData);
	}

	if (!this->IsDestroyed())
	{
		this->ForceNetUpdate();
		// a buncha other stuff
	}

	return true;
}