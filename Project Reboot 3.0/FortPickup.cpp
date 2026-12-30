#include "UObjectArray.h"
#include "FortPickup.h"
#include "mountedturret.h"
#include "pickup26.h"

#include "FortPawn.h"
#include "FortItemDefinition.h"
#include "FortPlayerState.h"
#include "FortPlayerPawn.h"
#include "FortGameModePickup.h"
#include "FortPlayerController.h"
#include <memcury.h>
#include "GameplayStatics.h"
#include "gui.h"
#include "net26.h"
#include "weaponmods28.h"

void AFortPickup::TossPickup(FVector FinalLocation, AFortPawn* ItemOwner, int OverrideMaxStackCount, bool bToss, uint8 InPickupSourceTypeFlags, uint8 InPickupSpawnSource)
{
	static auto fn = FindObject<UFunction>(L"/Script/FortniteGame.FortPickup.TossPickup");

	if (!fn)
		return;

	// Fill the parameters by name: newer builds added parameters (bShouldCombinePickupsWhenTossCompletes...)
	// which shifted the old fixed layout and sent pickups to the wrong place.
	static const std::string Path = "/Script/FortniteGame.FortPickup.TossPickup";
	static int FinalLocationOffset = FindOffsetStruct(Path, "FinalLocation", false);
	static int ItemOwnerOffset = FindOffsetStruct(Path, "ItemOwner", false);
	static int OverrideMaxStackCountOffset = FindOffsetStruct(Path, "OverrideMaxStackCount", false);
	static int bTossOffset = FindOffsetStruct(Path, "bToss", false);
	static int bShouldCombineOffset = FindOffsetStruct(Path, "bShouldCombinePickupsWhenTossCompletes", false);
	static int SourceTypeFlagsOffset = FindOffsetStruct(Path, "InPickupSourceTypeFlags", false);
	static int SpawnSourceOffset = FindOffsetStruct(Path, "InPickupSpawnSource", false);

	std::vector<uint8> Params(((UStruct*)fn)->GetPropertiesSize() + 16, 0);

	if (FinalLocationOffset != -1) *(FVector*)(Params.data() + FinalLocationOffset) = FinalLocation;
	if (ItemOwnerOffset != -1) *(AFortPawn**)(Params.data() + ItemOwnerOffset) = ItemOwner;
	if (OverrideMaxStackCountOffset != -1) *(int*)(Params.data() + OverrideMaxStackCountOffset) = OverrideMaxStackCount;
	if (bTossOffset != -1) *(bool*)(Params.data() + bTossOffset) = bToss;
	if (bShouldCombineOffset != -1) *(bool*)(Params.data() + bShouldCombineOffset) = true;
	if (SourceTypeFlagsOffset != -1) *(uint8*)(Params.data() + SourceTypeFlagsOffset) = InPickupSourceTypeFlags;
	if (SpawnSourceOffset != -1) *(uint8*)(Params.data() + SpawnSourceOffset) = InPickupSpawnSource;

	this->ProcessEvent(fn, Params.data());
}

void AFortPickup::SpawnMovementComponent()
{
	static auto ProjectileMovementComponentClass = FindObject<UClass>("/Script/Engine.ProjectileMovementComponent"); // UFortProjectileMovementComponent

	static auto MovementComponentOffset = this->GetOffset("MovementComponent");
	
	if (auto NewComponent = UGameplayStatics::SpawnObject(ProjectileMovementComponentClass, this))
	{
		this->Get(MovementComponentOffset) = NewComponent;
	}
	else
	{

	}
}

AFortPickup* AFortPickup::SpawnPickup(PickupCreateData& PickupData)
{
	// Was disabled on 23+ because pickups landed in the wrong place: TossPickup's parameters changed. Now filled by name.

	// 26.x: a loot roll once handed us an item definition that wasn't a live object (loaded on the spot during a
	// join), and the engine crashed reading it. Only spawn pickups for definitions that are real, settled objects.
	if (HasServerFixes())
	{
		auto Def = PickupData.ItemEntry ? (UObject*)PickupData.ItemEntry->GetItemDefinition() : nullptr;
		auto Item = Def && ChunkedObjects && !IsBadReadPtr(Def, 0x30) ? ChunkedObjects->GetItemByIndex(Def->InternalIndex) : nullptr;
		static auto ItemDefinitionClass = FindObject<UClass>(L"/Script/FortniteGame.FortItemDefinition");
		constexpr int32 BadInternal = int32(EInternalObjectFlags::Unreachable) | int32(EInternalObjectFlags::Garbage) | int32(EInternalObjectFlags::AsyncLoading) | int32(EInternalObjectFlags::PendingConstruction);
		constexpr int32 BadFlags = RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization;

		if (!Item || Item->Object != Def || (Item->Flags & BadInternal) || (Def->ObjectFlags & BadFlags) || (ItemDefinitionClass && !Def->IsA(ItemDefinitionClass)))
		{
			static int Logged = 0;

			if (Logged++ < 30)
				LOG_WARN(LogDev, "SpawnPickup: skipping a pickup with an unusable item definition ({}).", Item && Item->Object == Def ? Def->GetFullName() : "not a live object");

			return nullptr;
		}
	}

	if (PickupData.Source == -1)
		PickupData.Source = 0;
	if (PickupData.SourceType == -1)
		PickupData.SourceType = 0;

	if (PickupData.bToss)
	{
		auto TossedValue = EFortPickupSourceTypeFlag::GetTossedValue();

		if (TossedValue != -1)
		{
			if ((PickupData.SourceType & TossedValue) == 0) // if it already has tossed flag we dont wanna add it again..
			{
				// PickupData.SourceType |= TossedValue;
			}
		}
	}

	static auto FortPickupAthenaClass = FindObject<UClass>(L"/Script/FortniteGame.FortPickupAthena");
	auto PlayerState = PickupData.PawnOwner ? Cast<AFortPlayerState>(PickupData.PawnOwner->GetPlayerState()) : nullptr;

	auto Pickup = GetWorld()->SpawnActor<AFortPickup>(PickupData.OverrideClass ? PickupData.OverrideClass : FortPickupAthenaClass, PickupData.SpawnLocation, FQuat(), FVector(1, 1, 1));

	if (!Pickup)
		return nullptr;

	// 11.50: drops of chests came up as if they were a client's copy (role 1) and asleep, so nobody was ever sent them (FISH, 28 December).
	// Floor loot reaches players as it is. The toss below only works with the server's role.
	bool bWake = HasOldLootFixes() && PickupData.SourceType != EFortPickupSourceTypeFlag::GetFloorLootValue();
	bool bRoleFixed = bWake && Net26::EnsureAuthority(Pickup);

	static auto bRandomRotationOffset = Pickup->GetOffset("bRandomRotation", false);

	if (bRandomRotationOffset != -1)
	{
		Pickup->Get<bool>(bRandomRotationOffset) = PickupData.bRandomRotation;
	}

	static auto PawnWhoDroppedPickupOffset = Pickup->GetOffset("PawnWhoDroppedPickup");
	Pickup->Get<AFortPawn*>(PawnWhoDroppedPickupOffset) = PickupData.PawnOwner;

	auto PrimaryPickupItemEntry = Pickup->GetPrimaryPickupItemEntry();

	if (Addresses::PickupInitialize)
	{
		// Honestly this is the god function, it automatically handles special actors and automatically adds to state values, who else knows what it does.

		static void (*SetupPickup)(AFortPickup* Pickup, __int64 ItemEntry, TArray<FFortItemEntry> MultiItemPickupEntriesIGuess, bool bSplitOnPickup)
			= decltype(SetupPickup)(Addresses::PickupInitialize);

		TArray<FFortItemEntry> MultiItemPickupEntriesIGuess{};
		SetupPickup(Pickup, __int64(PickupData.ItemEntry), MultiItemPickupEntriesIGuess, false);
		FFortItemEntry::FreeArrayOfEntries(MultiItemPickupEntriesIGuess);
	}
	else
	{
		PrimaryPickupItemEntry->CopyFromAnotherItemEntry(PickupData.ItemEntry);
	}

	if (PrimaryPickupItemEntry && WeaponMods28::IsOn() && WeaponMods28::GetSlots(PrimaryPickupItemEntry).Num == 0)
		WeaponMods28::Copy(PrimaryPickupItemEntry, PickupData.ItemEntry);

	if (false && PlayerState)
	{
		if (auto GadgetItemDefinition = Cast<UFortGadgetItemDefinition>(PrimaryPickupItemEntry->GetItemDefinition()))
		{
			auto ASC = PlayerState->GetAbilitySystemComponent();

			if (GadgetItemDefinition->GetTrackedAttributes().Num() > 0)
			{
				PrimaryPickupItemEntry->SetStateValue(EFortItemEntryState::GenericAttributeValueSet, 1);
			}

			std::vector<float> AttributeValueVector;

			for (int i = 0; i < GadgetItemDefinition->GetTrackedAttributes().Num(); ++i)
			{
				auto& CurrentTrackedAttribute = GadgetItemDefinition->GetTrackedAttributes().at(i);

				// LOG_INFO(LogDev, "[{}] TrackedAttribute Attribute Property Name {}", i, GadgetItemDefinition->GetTrackedAttributes().at(i).GetAttributePropertyName());
				// LOG_INFO(LogDev, "[{}] TrackedAttribute Attribute Name {}", i, GadgetItemDefinition->GetTrackedAttributes().at(i).GetAttributeName());
				// LOG_INFO(LogDev, "[{}] TrackedAttribute Attribute Owner {}", i, GadgetItemDefinition->GetTrackedAttributes().at(i).AttributeOwner->GetPathName());

				if (!ASC)
					break;

				int CurrentAttributeValue = -1;

				for (int i = 0; i < ASC->GetSpawnedAttributes().Num(); ++i)
				{
					auto CurrentSpawnedAttribute = ASC->GetSpawnedAttributes().at(i);

					if (CurrentSpawnedAttribute->IsA(CurrentTrackedAttribute.AttributeOwner))
					{
						auto PropertyOffset = CurrentSpawnedAttribute->GetOffset(CurrentTrackedAttribute.GetAttributePropertyName());

						if (PropertyOffset != -1)
						{
							CurrentAttributeValue = CurrentSpawnedAttribute->GetPtr<FFortGameplayAttributeData>(PropertyOffset)->GetCurrentValue();
							break; // hm
						}
					}
				}

				// LOG_INFO(LogDev, "CurrentAttributeValue: {}", CurrentAttributeValue);

				if (CurrentAttributeValue != -1) // Found the attribute.
				{
					// im so smart

					AttributeValueVector.push_back(CurrentAttributeValue);
				}
			}

			for (int z = 0; z < PrimaryPickupItemEntry->GetGenericAttributeValues().Num(); z++) // First value must be the current value // dont ask me why fortnite keeps the old values in it too..
			{
				AttributeValueVector.push_back(PrimaryPickupItemEntry->GetGenericAttributeValues().at(z));
			}

			PrimaryPickupItemEntry->GetGenericAttributeValues().Free();

			for (auto& AttributeValue : AttributeValueVector)
			{
				PrimaryPickupItemEntry->GetGenericAttributeValues().Add(AttributeValue);
			}
		}
	}

	static auto PickupSourceTypeFlagsOffset = Pickup->GetOffset("PickupSourceTypeFlags", false);

	if (PickupSourceTypeFlagsOffset != -1)
	{
		// Pickup->Get<uint32>(PickupSourceTypeFlagsOffset) = (uint32)PickupData.SourceType; // Assuming its the same enum on older versions.
	}

	if (Pickup->Get<AFortPawn*>(PawnWhoDroppedPickupOffset))
	{
		// TODO Add EFortItemEntryState::DroppedFromPickup or whatever if it isn't found already.
	}

	PrimaryPickupItemEntry->GetCount() = PickupData.OverrideCount == -1 ? PickupData.ItemEntry->GetCount() : PickupData.OverrideCount;

	auto PickupLocationData = Pickup->GetPickupLocationData();

	auto CanCombineWithPickup = [&](AActor* OtherPickupActor) -> bool
	{
		auto OtherPickup = (AFortPickup*)OtherPickupActor;

		if (OtherPickup == PickupData.IgnoreCombineTarget || Pickup->GetPickupLocationData()->GetCombineTarget())
			return false;

		if (OtherPickup->GetPickupLocationData()->GetTossState() != EFortPickupTossState::AtRest)
			return false;

		if (PrimaryPickupItemEntry->GetItemDefinition() == OtherPickup->GetPrimaryPickupItemEntry()->GetItemDefinition())
		{
			if (OtherPickup->GetPrimaryPickupItemEntry()->GetCount() >= PrimaryPickupItemEntry->GetItemDefinition()->GetMaxStackSize()) // Other pickup is already at the max size.
				return false;

			return true;
		}

		return false;
	};

	if (Addresses::CombinePickupLea && bEnableCombinePickup)
	{
		PickupLocationData->SetCombineTarget((AFortPickup*)Pickup->GetClosestActor(AFortPickup::StaticClass(), 4, CanCombineWithPickup));
	}

	if (!PickupLocationData->GetCombineTarget()) // I don't think we should call TossPickup for every pickup anyways.
	{
		Pickup->TossPickup(PickupData.SpawnLocation, PickupData.PawnOwner, 0, PickupData.bToss, PickupData.SourceType, PickupData.Source);
	}
	else
	{
		auto ActorLocation = Pickup->GetActorLocation();
		auto CurrentActorLocation = PickupLocationData->GetCombineTarget()->GetActorLocation();

		int Dist = float(sqrtf(powf(CurrentActorLocation.X - ActorLocation.X, 2.0) + powf(CurrentActorLocation.Y - ActorLocation.Y, 2.0) + powf(CurrentActorLocation.Z - ActorLocation.Z, 2.0))) / 100.f;

		// LOG_INFO(LogDev, "Distance: {}", Dist);

		// our little remake of tosspickup

		PickupLocationData->GetLootFinalPosition() = PickupData.SpawnLocation;
		PickupLocationData->GetLootInitialPosition() = Pickup->GetActorLocation();
		PickupLocationData->GetFlyTime() = 1.f / Dist; // Higher the dist quicker it should be. // not right
		PickupLocationData->SetItemOwner(PickupData.PawnOwner);
		PickupLocationData->GetFinalTossRestLocation() = PickupLocationData->GetCombineTarget()->GetActorLocation();

		Pickup->OnRep_PickupLocationData();
		Pickup->ForceNetUpdate();
	}

	if (EFortPickupSourceTypeFlag::GetEnum() && ((PickupData.SourceType & EFortPickupSourceTypeFlag::GetContainerValue()) != 0)) // crashes if we do this then tosspickup
	{
		static auto bTossedFromContainerOffset = Pickup->GetOffset("bTossedFromContainer");
		static auto TossedMask = HasOldLootFixes() ? GetFieldMask(Pickup->GetProperty("bTossedFromContainer")) : (uint8_t)0xFF;

		if (TossedMask == 0xFF)
			Pickup->Get<bool>(bTossedFromContainerOffset) = true;
		else
			Pickup->SetBitfieldValue(bTossedFromContainerOffset, TossedMask, true); // It shares its byte with other switches.
		// Pickup->OnRep_TossedFromContainer();
	}

	if (Fortnite_Version < 6)
	{
		Pickup->SpawnMovementComponent();
	}

	if (bWake)
	{
		static int Logged = 0;
		int Before = (int)Pickup->GetNetDormancy();
		Pickup->FlushNetDormancy();
		Pickup->SetNetDormancy(ENetDormancy::DORM_Awake);
		Pickup->ForceNetUpdate();

		if (Logged++ < 20)
		{
			LOG_INFO(LogDev, "Pickup {}: role {}, dormancy {} before, {} now, toss state {}.", Pickup->GetName(), bRoleFixed ? "was a client's, fixed" : "ok", Before, (int)Pickup->GetNetDormancy(),
				(int)PickupLocationData->GetTossState());
		}
	}

	return Pickup;
}

AFortPickup* AFortPickup::SpawnPickup(FFortItemEntry* ItemEntry, FVector Location,
	uint8 PickupSource, uint8 SpawnSource,
	class AFortPawn* Pawn, UClass* OverrideClass, bool bToss, int OverrideCount, AFortPickup* IgnoreCombinePickup)
{
	PickupCreateData CreateData;
	CreateData.ItemEntry = ItemEntry;
	CreateData.SpawnLocation = Location;
	CreateData.Source = SpawnSource;
	CreateData.SourceType = PickupSource;
	CreateData.PawnOwner = Pawn;
	CreateData.OverrideClass = OverrideClass;
	CreateData.bToss = bToss;
	CreateData.IgnoreCombineTarget = IgnoreCombinePickup;
	CreateData.OverrideCount = OverrideCount;

	return AFortPickup::SpawnPickup(CreateData);
}

void AFortPickup::CombinePickupHook(AFortPickup* Pickup)
{
	// LOG_INFO(LogDev, "CombinePickupHook!");

	auto PickupToCombineInto = (AFortPickup*)Pickup->GetPickupLocationData()->GetCombineTarget();

	if (PickupToCombineInto->IsActorBeingDestroyed())
		return;

	const int IncomingCount = Pickup->GetPrimaryPickupItemEntry()->GetCount();
	const int OriginalCount = PickupToCombineInto->GetPrimaryPickupItemEntry()->GetCount();

	// add more checks?

	auto ItemDefinition = PickupToCombineInto->GetPrimaryPickupItemEntry()->GetItemDefinition();

	int CountToAdd = IncomingCount;

	if (OriginalCount + CountToAdd > ItemDefinition->GetMaxStackSize())
	{
		const int OverStackCount = OriginalCount + CountToAdd - ItemDefinition->GetMaxStackSize();
		CountToAdd = ItemDefinition->GetMaxStackSize() - OriginalCount;

		auto ItemOwner = Pickup->GetPickupLocationData()->GetItemOwner();

		PickupCreateData CreateData;
		CreateData.ItemEntry = FFortItemEntry::MakeItemEntry(ItemDefinition, OverStackCount, 0, MAX_DURABILITY, Pickup->GetPrimaryPickupItemEntry()->GetLevel());
		CreateData.SpawnLocation = PickupToCombineInto->GetActorLocation();
		CreateData.PawnOwner = ItemOwner;
		CreateData.SourceType = EFortPickupSourceTypeFlag::GetPlayerValue();
		CreateData.IgnoreCombineTarget = PickupToCombineInto;
		CreateData.bShouldFreeItemEntryWhenDeconstructed = true;

		auto NewOverStackPickup = AFortPickup::SpawnPickup(CreateData);
	}

	PickupToCombineInto->GetPrimaryPickupItemEntry()->GetCount() += CountToAdd;
	PickupToCombineInto->OnRep_PrimaryPickupItemEntry();

	PickupToCombineInto->ForceNetUpdate();
	PickupToCombineInto->FlushNetDormancy();

	Pickup->K2_DestroyActor();
}

// The game's own end of a pickup's flight, where we know it.
static char FinishPickup(AFortPickup* Pickup)
{
	return AFortPickup::CompletePickupAnimationOriginal ? AFortPickup::CompletePickupAnimationOriginal(Pickup) : 0;
}

char AFortPickup::CompletePickupAnimationHook(AFortPickup* Pickup)
{
	// 26.x: the item was already given when the player picked it up; the pickup is only waiting to be removed.
	if (Pickup26::IsOn() && Pickup26::WasGiven(Pickup))
		return 0;

	// Mark it before giving, so the game's own end-of-flight call and our fallback can't both give it.
	if (Pickup26::IsOn())
	{
		static int Logged = 0;

		if (Logged++ < 10)
			LOG_INFO(LogDev, "Pickup: giving {} (CompletePickupAnimation).", Pickup->GetName());

		Pickup26::MarkGiven(Pickup);
		Pickup26::DestroyLater(Pickup, 0.3f); // In case the game doesn't remove it after the flight.
	}

	auto Pawn = Cast<AFortPlayerPawn>(Pickup->GetPickupLocationData()->GetPickupTarget());

	if (!Pawn)
		return FinishPickup(Pickup);

	auto PlayerController = Cast<AFortPlayerController>(Pawn->GetController());

	if (!PlayerController)
		return FinishPickup(Pickup);

	auto WorldInventory = PlayerController->GetWorldInventory();

	if (!WorldInventory)
		return FinishPickup(Pickup);

	auto PickupEntry = Pickup->GetPrimaryPickupItemEntry();

	auto PickupItemDefinition = Cast<UFortWorldItemDefinition>(PickupEntry->GetItemDefinition());
	auto IncomingCount = PickupEntry->GetCount();

	if (!PickupItemDefinition)
		return FinishPickup(Pickup);

	if (auto GameModePickup = Cast<AFortGameModePickup>(Pickup))
	{
		LOG_INFO(LogDev, "GameModePickup!");
		return FinishPickup(Pickup);
	}

	auto& ItemInstances = WorldInventory->GetItemList().GetItemInstances();

	if (HasServerFixes())
	{
		static int StackLogged = 0;

		if (StackLogged++ < 200)
		{
			std::string Existing;

			for (int i = 0; i < ItemInstances.Num(); ++i)
			{
				auto Entry = ItemInstances.at(i) ? ItemInstances.at(i)->GetItemEntry() : nullptr;

				if (Entry && Entry->GetItemDefinition() == PickupItemDefinition)
					Existing += std::format("{} (level {}) ", Entry->GetCount(), Entry->GetLevel());
			}

			LOG_INFO(LogDev, "Pickup stack: {} x{} (level {}), max stack {}, multiple stacks {}, already held: {}.", PickupItemDefinition->GetName(), IncomingCount, Pickup->GetPrimaryPickupItemEntry()->GetLevel(),
				PickupItemDefinition->GetMaxStackSize(), PickupItemDefinition->DoesAllowMultipleStacks(), Existing.empty() ? "none" : Existing);
		}
	}

	auto& CurrentItemGuid = Pickup->GetPickupLocationData()->GetPickupGuid(); // Pawn->CurrentWeapon->ItemEntryGuid;

	auto ItemInstanceToSwap = WorldInventory->FindItemInstance(CurrentItemGuid);

	// if (!ItemInstanceToSwap)
		// return FinishPickup(Pickup);

	auto ItemEntryToSwap = ItemInstanceToSwap ? ItemInstanceToSwap->GetItemEntry() : nullptr;
	auto ItemDefinitionToSwap = ItemEntryToSwap ? Cast<UFortWorldItemDefinition>(ItemEntryToSwap->GetItemDefinition()) : nullptr;
	bool bHasSwapped = false;

	int cpyCount = IncomingCount;

	auto PawnLoc = Pawn->GetActorLocation();
	auto ItemDefGoingInPrimary = IsPrimaryQuickbar(PickupItemDefinition);

	std::vector<std::pair<FFortItemEntry*, FFortItemEntry*>> PairsToMarkDirty; // vector of sets or something so no duplicates??
	
	if (bDebugPrintSwapping)
		LOG_INFO(LogDev, "Start cpyCount: {}", cpyCount);

	bool bWasHoldingSameItemWhenSwap = false;

	FGuid NewSwappedItem = FGuid(-1, -1, -1, -1);

	bool bForceDontAddItem = false;
	bool bForceOverflow = false;

	while (cpyCount > 0)
	{
		int PrimarySlotsFilled = 0;
		bool bEverStacked = false;
		bool bDoesStackExist = false;

		bool bIsInventoryFull = false;
		bool bCountAgain = false;

		for (int i = 0; i < ItemInstances.Num(); ++i)
		{
			auto ItemInstance = ItemInstances.at(i);
			auto CurrentItemEntry = ItemInstance->GetItemEntry();

			if (ItemDefGoingInPrimary && IsPrimaryQuickbar(CurrentItemEntry->GetItemDefinition()))
			{
				int AmountOfSlotsTakenUp = 1; // TODO
				PrimarySlotsFilled += AmountOfSlotsTakenUp;
			}

			// LOG_INFO(LogDev, "[{}] PrimarySlotsFilled: {}", i, PrimarySlotsFilled);

			bIsInventoryFull = (PrimarySlotsFilled /* - 6 */) >= 5;

			if (bIsInventoryFull || (PlayerController->HasTryPickupSwap() ? PlayerController->ShouldTryPickupSwap() : false)) // probs shouldnt do in loop but alr
			{
				if (PlayerController->HasTryPickupSwap())
					PlayerController->ShouldTryPickupSwap() = false;

				if (ItemInstanceToSwap && MountedTurret::CanBeDropped(Pawn, ItemDefinitionToSwap) && !bHasSwapped && ItemDefGoingInPrimary) // swap
				{
					if (ItemEntryToSwap->GetCount() > 0) // An empty item (a used up remote explosive) just goes away.
						SpawnPickup(ItemEntryToSwap, PawnLoc, EFortPickupSourceTypeFlag::GetPlayerValue(), 0, Pawn);

					auto CurrentWeapon = Pawn->GetCurrentWeapon();

					if (CurrentWeapon)
					{
						bWasHoldingSameItemWhenSwap = CurrentWeapon->GetItemEntryGuid()  == ItemInstanceToSwap->GetItemEntry()->GetItemGuid();
					}

					// THIS IS NOT PROPER! We should use the commented code but there are some bugs idk why.

					WorldInventory->RemoveItem(CurrentItemGuid, nullptr, ItemEntryToSwap->GetCount(), true);

					/*
					auto NewItemCount = cpyCount > PickupItemDefinition->GetMaxStackSize() ? PickupItemDefinition->GetMaxStackSize() : cpyCount;

					std::pair<FFortItemEntry*, FFortItemEntry*> Pairs;
					WorldInventory->SwapItem(CurrentItemGuid, PickupEntry, cpyCount, &Pairs);
					PairsToMarkDirty.push_back(Pairs);

					cpyCount -= NewItemCount;
					*/

					bHasSwapped = true;

					if (bDebugPrintSwapping)
						LOG_INFO(LogDev, "[{}] Swapping: {}", i, ItemDefinitionToSwap->GetFullName());

					// bForceDontAddItem = true;

					// There is a free slot now. Going on with the old count dropped the new item on the ground as well, unless
					// the slots happened to come last in the list.
					bCountAgain = true;
					break;
				}
			}

			if (CurrentItemEntry->GetItemDefinition() == PickupItemDefinition)
			{
				if (bDebugPrintSwapping)
					LOG_INFO(LogDev, "[{}] Found stack of item!", i);

				if (CurrentItemEntry->GetCount() < PickupItemDefinition->GetMaxStackSize())
				{
					int OverStack = CurrentItemEntry->GetCount() + cpyCount - PickupItemDefinition->GetMaxStackSize();
					int AmountToStack = OverStack > 0 ? cpyCount - OverStack : cpyCount;

					cpyCount -= AmountToStack;

					std::pair<FFortItemEntry*, FFortItemEntry*> Pairs;
					WorldInventory->ModifyCount(ItemInstance, AmountToStack, false, &Pairs, false, true);
					PairsToMarkDirty.push_back(Pairs);

					bEverStacked = true;

					if (bDebugPrintSwapping)
						LOG_INFO(LogDev, "[{}] We are stacking {}.", i, AmountToStack);

					// if (cpyCount > 0)
						// break;
				}

				bDoesStackExist = true;
			}

			if ((bIsInventoryFull || bForceOverflow) && cpyCount > 0) // overflow
			{
				if (bDebugPrintSwapping)
					LOG_INFO(LogDev, "[{}] Overflow", i);

				UFortWorldItemDefinition* ItemDefinitionToSpawn = PickupItemDefinition;
				int AmountToSpawn = cpyCount > PickupItemDefinition->GetMaxStackSize() ? PickupItemDefinition->GetMaxStackSize() : cpyCount;

				int LoadedAmmo = 0;

				// SpawnPickup(ItemDefinitionToSpawn, PawnLoc, AmountToSpawn, EFortPickupSourceTypeFlag::Player, EFortPickupSpawnSource::Unset, -1, Pawn);
				SpawnPickup(PickupEntry, PawnLoc, EFortPickupSourceTypeFlag::GetPlayerValue(), 0, Pawn, nullptr, true, AmountToSpawn);
				cpyCount -= AmountToSpawn;
				bForceOverflow = false;
			}

			if (cpyCount <= 0)
				break;
		}

		if (bCountAgain)
			continue;

		if (cpyCount > 0 && !bIsInventoryFull && !bForceDontAddItem)
		{
			if (bDebugPrintSwapping)
				LOG_INFO(LogDev, "Attempting to add to inventory.");

			if (bDoesStackExist ? PickupItemDefinition->DoesAllowMultipleStacks() : true)
			{
				auto NewItemCount = cpyCount > PickupItemDefinition->GetMaxStackSize() ? PickupItemDefinition->GetMaxStackSize() : cpyCount;

				auto NewAndModifiedInstances = WorldInventory->AddItem(PickupEntry, nullptr, true, NewItemCount);

				auto NewVehicleInstance = NewAndModifiedInstances.first[0];

				if (!NewVehicleInstance)
					continue;
				else
					cpyCount -= NewItemCount;

				if (bDebugPrintSwapping)
					LOG_INFO(LogDev, "Added item with count {} to inventory.", NewItemCount);

				if (bHasSwapped && NewSwappedItem == FGuid(-1, -1, -1, -1))
				{
					NewSwappedItem = NewVehicleInstance->GetItemEntry()->GetItemGuid();
				}
			}
			else
			{
				bForceOverflow = true;
			}
		}
	}

	// auto Item = GiveItem(PlayerController, ItemDef, cpyCount, CurrentPickup->PrimaryPickupItemEntry.LoadedAmmo, true);

	/* for (int i = 0; i < Pawn->IncomingPickups.Num(); ++i)
	{
		Pawn->IncomingPickups[i]->PickupLocationData.PickupGuid = Item->ItemEntry.ItemGuid;
	} */

	// What fills the slots, when a pickup was turned away or swapped.
	if (HasServerFixes() && ItemDefGoingInPrimary)
	{
		std::string Slots;
		int Filled = 0;

		for (int i = 0; i < ItemInstances.Num(); ++i)
		{
			auto Entry = ItemInstances.at(i)->GetItemEntry();

			if (!IsPrimaryQuickbar(Entry->GetItemDefinition()))
				continue;

			++Filled;
			Slots += std::format("{}{} x{}", Slots.empty() ? "" : ", ", Entry->GetItemDefinition()->GetName(), Entry->GetCount());
		}

		static int Logged = 0;

		if (Logged++ < 200)
			LOG_INFO(LogDev, "Pickup done: {}{}, {} slots: {}.", PickupItemDefinition->GetName(), bHasSwapped ? " (swapped)" : "", Filled, Slots);
	}

	WorldInventory->Update(PairsToMarkDirty.size() == 0);

	for (auto& [key, value] : PairsToMarkDirty)
	{
		WorldInventory->GetItemList().MarkItemDirty(key);
		WorldInventory->GetItemList().MarkItemDirty(value);
	}

	if (bWasHoldingSameItemWhenSwap && NewSwappedItem != FGuid(-1, -1, -1, -1))
	{
		PlayerController->ClientEquipItem(NewSwappedItem, true);
	}

	return FinishPickup(Pickup);
}

UClass* AFortPickup::StaticClass()
{
	static auto Class = FindObject<UClass>("/Script/FortniteGame.FortPickup");
	return Class;
}