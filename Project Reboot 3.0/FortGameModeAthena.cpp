#include "FortGameModeAthena.h"
#include "aircraft26.h"
#include "net26.h"

#include "FortPlayerControllerAthena.h"
#include "FortPlaysetItemDefinition.h"
#include "FortAthenaCreativePortal.h"
#include "BuildingContainer.h"
#include "MegaStormManager.h"
#include "FortLootPackage.h"
#include "UObjectArray.h"
#include "FortPlayerPawn.h"
#include "FortPickup.h"
#include "bots.h"
#include "warmup.h"
#include "knownaddresses.h"

#include "FortAbilitySet.h"
#include "NetSerialization.h"
#include "GameplayStatics.h"
#include "DataTableFunctionLibrary.h"
#include "LevelStreamingDynamic.h"
#include "KismetStringLibrary.h"
#include "SoftObjectPtr.h"
#include "discord.h"
#include "BuildingGameplayActorSpawnMachine.h"
#include "BP_IslandScripting.h"

#include "vehicles.h"
#include "globals.h"
#include "events.h"
#include "FortPlaylistAthena.h"
#include "reboot.h"
#include "ai.h"
#include "gamebots11.h"
#include "testmode.h"
#include "Map.h"
#include "OnlineReplStructs.h"
#include "BGA.h"
#include "vendingmachine.h"
#include "FortAthenaMutator.h"
#include "calendar.h"
#include "gui.h"
#include <random>
#include "TSubclassOf.h"
#include "FortAthenaSupplyDrop.h"

static UFortPlaylistAthena* GetPlaylistToUse()
{
	// LOG_DEBUG(LogDev, "PlaylistName: {}", PlaylistName);

	auto Playlist = FindObject<UFortPlaylistAthena>(PlaylistName);

	if (Globals::bGoingToPlayEvent)
	{
		if (Fortnite_Version != 12.61)
		{
			auto EventPlaylist = GetEventPlaylist();

			if (!EventPlaylist)
			{
				LOG_ERROR(LogPlaylist, "No event playlist! Turning off going to play event");
				Globals::bGoingToPlayEvent = false;
			}
			else
			{
				Playlist = EventPlaylist;
			}
		}
	}

	// SET OVERRIDE PLAYLIST DOWN HERE

	if (Globals::bCreative)
		Playlist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/Creative/Playlist_PlaygroundV2.Playlist_PlaygroundV2");

	// Playlist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/Respawn/Variants/Respawn_Vamp/Playlist_Respawn_Vamp_Solo.Playlist_Respawn_Vamp_Solo");

	return Playlist;
}

enum class EFortAthenaPlaylist : uint8_t
{
	AthenaSolo = 0,
	AthenaDuo = 1,
	AthenaSquad = 2,
	EFortAthenaPlaylist_MAX = 3
};

EFortAthenaPlaylist GetPlaylistForOldVersion()
{
	return PlaylistName.contains("Solo") ? EFortAthenaPlaylist::AthenaSolo : PlaylistName.contains("Duo")
		? EFortAthenaPlaylist::AthenaDuo : PlaylistName.contains("Squad")
		? EFortAthenaPlaylist::AthenaSquad : EFortAthenaPlaylist::AthenaSolo;
}

FName AFortGameModeAthena::RedirectLootTier(const FName& LootTier)
{
	// Names are 4 bytes from 22.40 on (ours 8), so this map's entries are smaller than we would read them: garbage on 26.30, and a
	// crash on 27.11 (148 times on 27 December). It isn't needed there: the two groups that matter are below.
	static auto RedirectAthenaLootTierGroupsOffset = HasNewLoot() ? -1 : this->GetOffset("RedirectAthenaLootTierGroups", false);

	if (RedirectAthenaLootTierGroupsOffset == -1)
	{
		static auto Loot_TreasureFName = UKismetStringLibrary::Conv_StringToName(L"Loot_Treasure");
		static auto Loot_AmmoFName = UKismetStringLibrary::Conv_StringToName(L"Loot_Ammo");

		// Compared by index only: the other 4 bytes of a name in the game's memory are something else.
		if (LootTier.ComparisonIndex.Value == Loot_TreasureFName.ComparisonIndex.Value)
			return UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaTreasure");

		if (LootTier.ComparisonIndex.Value == Loot_AmmoFName.ComparisonIndex.Value)
			return UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaAmmoLarge");
		
		return LootTier;
	}

	auto& RedirectAthenaLootTierGroups = Get<TMap<FName, FName>>(RedirectAthenaLootTierGroupsOffset);

	for (auto& Pair : RedirectAthenaLootTierGroups)
	{
		auto& Key = Pair.Key();
		auto& Value = Pair.Value();

		// LOG_INFO(LogDev, "[{}] {} {}", i, Key.ComparisonIndex.Value ? Key.ToString() : "NULL", Key.ComparisonIndex.Value ? Value.ToString() : "NULL");

		if (Key == LootTier)
		{
			return Value;
		}
	}

	return LootTier;
}

UClass* AFortGameModeAthena::GetVehicleClassOverride(UClass* DefaultClass)
{
	static auto GetVehicleClassOverrideFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameModeAthena.GetVehicleClassOverride");

	if (!GetVehicleClassOverrideFn)
		return DefaultClass;

	struct { UClass* DefaultClass; UClass* ReturnValue; } GetVehicleClassOverride_Params{DefaultClass};
	
	this->ProcessEvent(GetVehicleClassOverrideFn, &GetVehicleClassOverride_Params);

	return GetVehicleClassOverride_Params.ReturnValue;
}

void AFortGameModeAthena::SkipAircraft()
{
	// reversed from 10.40

	auto GameState = GetGameStateAthena();

	static auto bGameModeWillSkipAircraftOffset = GameState->GetOffset("bGameModeWillSkipAircraft", false);

	if (bGameModeWillSkipAircraftOffset != -1) // hmm?
		GameState->Get<bool>(bGameModeWillSkipAircraftOffset) = true; 

	static auto OnAircraftExitedDropZoneFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameModeAthena.OnAircraftExitedDropZone");

	static auto AircraftsOffset = GameState->GetOffset("Aircrafts", false);

	if (AircraftsOffset == -1)
	{
		static auto AircraftOffset = GameState->GetOffset("Aircraft");
		this->ProcessEvent(OnAircraftExitedDropZoneFn, &GameState->Get<AActor*>(AircraftOffset));
	}
	else
	{
		auto Aircrafts = GameState->GetPtr<TArray<AActor*>>(AircraftsOffset);

		for (int i = 0; i < Aircrafts->Num(); i++)
		{
			this->ProcessEvent(OnAircraftExitedDropZoneFn, &Aircrafts->at(i));
		}
	}
}

void AFortGameModeAthena::HandleSpawnRateForActorClass(UClass* ActorClass, float SpawnPercentage)
{
	TArray<AActor*> AllActors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ActorClass);

	int AmmoBoxesToDelete = std::round(AllActors.Num() - ((AllActors.Num()) * (SpawnPercentage / 100)));

	while (AmmoBoxesToDelete)
	{
		AllActors.at(rand() % AllActors.Num())->K2_DestroyActor();
		AmmoBoxesToDelete--;
	}
}

void AFortGameModeAthena::StartAircraftPhase()
{
	// The game kills every pawn that is still on the warmup island when its own bus starts (24.40: all 95 bots at once), so
	// bots board first, like players do.
	if (HasServerFixes() && !Aircraft26::IsSupported())
	{
		for (auto B : FishBots::AllBots)
		{
			if (B && B->IsAlive())
				FishBots::BoardBus(B);
		}
	}

	if (Addresses::StartAircraftPhase 
		&& Fortnite_Version < 24 // ig they load or sometrhing gg
		) 
	{
		static void (*StartAircraftPhaseOriginal)(AFortGameModeAthena*, bool bDoNotSpawnAircraft) = decltype(StartAircraftPhaseOriginal)(Addresses::StartAircraftPhase);
		StartAircraftPhaseOriginal(this, false); // love the double negative Fortnite
	}
	else if (Aircraft26::IsSupported())
	{
		// 26.x has no native StartAircraftPhase and the startaircraft cheat is stripped. End the warmup countdown
		// (on the GamePhaseLogic component) a few seconds from now so the game's own phase logic starts the bus.
		auto GameState = Cast<AFortGameStateAthena>(GetGameState());
		LOG_INFO(LogDev, "StartAircraftPhase (26.x): starting the bus ourselves, GamePhase {}.", GameState ? (int)GameState->GetGamePhase() : -1);
		Aircraft26::bStartAsked = true; // the next tick does it, as buttons come from another thread
	}
	else
	{
		UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), L"startaircraft", nullptr);
	}
}

void AFortGameModeAthena::OverrideBattleBus(AFortGameStateAthena* GameState, UObject* OverrideBattleBusSkin)
{
	if (!OverrideBattleBusSkin)
	{
		LOG_WARN(LogGame, "OverrideBattleBus not found! Equipping default battle bus.");
		return;
	}

	static auto DefaultBattleBusOffset = GameState->GetOffset("DefaultBattleBus");
	GameState->Get(DefaultBattleBusOffset) = OverrideBattleBusSkin;

	static auto FortAthenaAircraftClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAircraft");
	auto AllAircrafts = UGameplayStatics::GetAllActorsOfClass(GetWorld(), FortAthenaAircraftClass);

	for (int i = 0; i < AllAircrafts.Num(); ++i)
	{
		auto Aircraft = AllAircrafts.at(i);

		static auto DefaultBusSkinOffset = Aircraft->GetOffset("DefaultBusSkin");
		Aircraft->Get(DefaultBusSkinOffset) = OverrideBattleBusSkin;

		static auto SpawnedCosmeticActorOffset = Aircraft->GetOffset("SpawnedCosmeticActor");
		auto SpawnedCosmeticActor = Aircraft->Get<AActor*>(SpawnedCosmeticActorOffset);

		if (SpawnedCosmeticActor)
		{
			static auto ActiveSkinOffset = SpawnedCosmeticActor->GetOffset("ActiveSkin");
			SpawnedCosmeticActor->Get(ActiveSkinOffset) = OverrideBattleBusSkin;
		}
	}
}

void AFortGameModeAthena::OverrideSupplyDrop(AFortGameStateAthena* GameState, UClass* OverrideSupplyDropBusClass)
{
	if (!OverrideSupplyDropBusClass)
	{
		LOG_WARN(LogGame, "OverrideSuppyDrop not found! Equipping default supply drop.");
		return;
	}

	static auto MapInfoOffset = GameState->GetOffset("MapInfo");
	auto MapInfo = GameState->Get<AFortAthenaMapInfo*>(MapInfoOffset);

	if (!MapInfo)
	{
		LOG_WARN(LogGame, "[OverrideSupplyDrop] No MapInfo!");
		return;
	}

	static auto SupplyDropInfoListOffset = MapInfo->GetOffset("SupplyDropInfoList", false);

	if (SupplyDropInfoListOffset == -1)
		return;

	auto& SupplyDropInfoList = MapInfo->Get<TArray<UFortSupplyDropInfo*>>(SupplyDropInfoListOffset);

	if (SupplyDropInfoList.Num() == 0)
	{
		LOG_WARN(LogGame, "No SupplyDropInfoList!");
		return;
	}

	auto FirstSupplyDropInfo = SupplyDropInfoList.at(0);

	if (!FirstSupplyDropInfo)
	{
		LOG_WARN(LogGame, "No FirstSupplyDropInfo!");
		return;
	}

	static auto SupplyDropClassOffset = FirstSupplyDropInfo->GetOffset("SupplyDropClass");
	FirstSupplyDropInfo->Get<TSubclassOf<AFortAthenaSupplyDrop*>>(SupplyDropClassOffset) = OverrideSupplyDropBusClass;

	LOG_INFO(LogGame, "Overridden SupplyDropClass: {}", OverrideSupplyDropBusClass->GetFullName());
}

void AFortGameModeAthena::PauseSafeZone(bool bPaused)
{
	auto GameState = GetGameStateAthena();

	static auto bSafeZonePausedOffset = GameState->GetOffset("bSafeZonePaused");
	GameState->IsSafeZonePaused() = bPaused;

	auto SafeZoneIndicator = GetSafeZoneIndicator();

	if (!SafeZoneIndicator)
		return;

	static auto TimeRemainingWhenPhasePausedOffset = this->GetOffset("TimeRemainingWhenPhasePaused");

	if (bPaused)
		this->Get<float>(TimeRemainingWhenPhasePausedOffset) = SafeZoneIndicator->GetSafeZoneFinishShrinkTime() - GameState->GetServerWorldTimeSeconds();
	else
		SafeZoneIndicator->GetSafeZoneFinishShrinkTime() = GameState->GetServerWorldTimeSeconds() + this->Get<float>(TimeRemainingWhenPhasePausedOffset);
}

void AFortGameModeAthena::OnAircraftEnteredDropZoneHook(AFortGameModeAthena* GameModeAthena, AActor* Aircraft)
{
	LOG_INFO(LogDev, "OnAircraftEnteredDropZoneHook!");

	OnAircraftEnteredDropZoneOriginal(GameModeAthena, Aircraft);

	if (Globals::bLateGame.load())
	{
		auto GameState = Cast<AFortGameStateAthena>(GameModeAthena->GetGameState());
		GameState->SkipAircraft();
	}
}

AFortSafeZoneIndicator* AFortGameModeAthena::GetSafeZoneIndicator()
{
	static auto SafeZoneIndicatorOffset = GetOffset("SafeZoneIndicator", false);

	if (SafeZoneIndicatorOffset != -1)
		return Get<AFortSafeZoneIndicator*>(SafeZoneIndicatorOffset);

	// 26.x: moved to the GameState's game phase component.
	auto GameState = Cast<AFortGameStateAthena>(GetGameState());
	auto PhaseLogic = GameState ? GameState->GetGamePhaseLogic() : nullptr;

	if (!PhaseLogic)
		return nullptr;

	static auto PhaseLogicOffset = PhaseLogic->GetOffset("SafeZoneIndicator", false);
	return PhaseLogicOffset == -1 ? nullptr : PhaseLogic->Get<AFortSafeZoneIndicator*>(PhaseLogicOffset);
}

void SetupEverythingAI() // find better name lol
{
	PlayerBot::InitializeBotClasses();
	// SetupAIGoalManager();
	// SetupAIDirector();

	if (GameBots11::IsActive())
		GameBots11::Setup();
	else
		SetupServerBotManager();

	// SetupNavConfig(UKismetStringLibrary::Conv_StringToName(L"MANG"));
}

// Players are only let in once the server has finished loading. A join while packages were still streaming in
// made the first player's setup (warmup floor loot) read half-loaded game features and crash the server.
// Ready = the number of objects mid-load is zero or unchanged for 3 checks in a row (one per second), and at least
// 5 seconds have passed since the first check.
static bool IsServerReadyForPlayers(int Restart)
{
	static int CheckingRestart = -1;
	static ULONGLONG FirstCheck = 0;
	static ULONGLONG LastCheck = 0;
	static int IdleChecks = 0;
	static int LastLoading = -1;
	static bool bTimedOut = false;

	if (CheckingRestart != Restart)
	{
		CheckingRestart = Restart;
		FirstCheck = LastCheck = 0;
		IdleChecks = 0;
		LastLoading = -1;
		bTimedOut = false;
	}

	auto Now = GetTickCount64();

	if (FirstCheck == 0)
	{
		FirstCheck = Now;
		LOG_INFO(LogNet, "Waiting for the server to finish loading before accepting players.");
	}

	if (Now - LastCheck < 1000)
		return false;

	LastCheck = Now;

	int Loading = 0;

	if (ChunkedObjects)
	{
		constexpr int32 LoadingInternalFlags = int32(EInternalObjectFlags::AsyncLoading) | int32(EInternalObjectFlags::PendingConstruction);
		constexpr int32 LoadingObjectFlags = RF_NeedLoad | RF_NeedPostLoad | RF_WillBeLoaded;

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Item = ChunkedObjects->GetItemByIndex(i);
			auto Object = Item ? Item->Object : nullptr;

			if (Object && ((Item->Flags & LoadingInternalFlags) || (Object->ObjectFlags & LoadingObjectFlags)))
				++Loading;
		}
	}

	// Some objects can keep a loading flag forever, so a count that stops changing also counts as idle.
	IdleChecks = (Loading == 0 || Loading == LastLoading) ? IdleChecks + 1 : 0;
	LastLoading = Loading;

	if (IdleChecks >= 3 && Now - FirstCheck >= 5000)
	{
		LOG_INFO(LogNet, "Server finished loading after {:.1f}s, accepting players.", (Now - FirstCheck) / 1000.0);
		return true;
	}

	if (Now - FirstCheck >= 120000)
	{
		if (!bTimedOut)
			LOG_WARN(LogNet, "Still {} objects loading after 120s, accepting players anyway.", Loading);

		bTimedOut = true;
		return true;
	}

	LOG_INFO(LogNet, "Not accepting players yet: {} objects still loading.", Loading);
	return false;
}

// The Block (7.10 to 10.40) has several slots in the same place, and only some hold a creator's build. The others load an empty
// plot. Which ones do differs per version: on 10.40 only SLAB_1, which also has the special chest.
static AActor* FindTheBlock()
{
	AActor* Fallback = nullptr;

	for (auto Name : { "SLAB_2", "SLAB_1", "SLAB_3", "SLAB_4" })
	{
		auto Slot = FindObject<AActor>(std::string("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.") + Name);

		if (!Slot)
			continue;

		if (!Fallback)
			Fallback = Slot;

		auto WorldsOffset = Slot->GetOffset("AdditionalWorlds", false);

		if (WorldsOffset == -1)
			continue;

		auto& Worlds = Slot->Get<TArray<TSoftObjectPtr<UObject>>>(WorldsOffset);

		if (Worlds.Num() <= 0)
			continue;

		auto Path = Worlds.AtPtr(0, GetSoftObjectSize())->SoftObjectPtr.ObjectID.GetPathString();
		LOG_INFO(LogDev, "The Block: {} loads {}.", Name, Path);

		if (!Path.empty() && Path != "None" && Path.find("Blank") == std::string::npos)
			return Slot;
	}

	if (Fallback)
		LOG_WARN(LogDev, "The Block: no slot with a build found, showing {}.", Fallback->GetName());

	return Fallback;
}

bool AFortGameModeAthena::Athena_ReadyToStartMatchHook(AFortGameModeAthena* GameMode)
{
	Globals::bHitReadyToStartMatch = true;

	auto GameState = GameMode->GetGameStateAthena();

	auto SetPlaylist = [&GameState, &GameMode](UObject* Playlist, bool bOnRep) -> void {
		if (Fortnite_Version >= 6.10)
		{
			auto CurrentPlaylistInfo = GameState->GetPtr<FFastArraySerializer>("CurrentPlaylistInfo");

			static auto PlaylistReplicationKeyOffset = FindOffsetStruct("/Script/FortniteGame.PlaylistPropertyArray", "PlaylistReplicationKey");
			static auto BasePlaylistOffset = FindOffsetStruct("/Script/FortniteGame.PlaylistPropertyArray", "BasePlaylist");
			static auto OverridePlaylistOffset = FindOffsetStruct("/Script/FortniteGame.PlaylistPropertyArray", "OverridePlaylist");

			*(UObject**)(__int64(CurrentPlaylistInfo) + BasePlaylistOffset) = Playlist;
			*(UObject**)(__int64(CurrentPlaylistInfo) + OverridePlaylistOffset) = Playlist;

			(*(int*)(__int64(CurrentPlaylistInfo) + PlaylistReplicationKeyOffset))++;
			CurrentPlaylistInfo->MarkArrayDirty();

			auto aeuh = *(UObject**)(__int64(CurrentPlaylistInfo) + BasePlaylistOffset);

			if (aeuh)
			{
				GameMode->SetCurrentPlaylistName(aeuh);

				/* if (Fortnite_Version >= 13)
				{
					static auto LastSafeZoneIndexOffset = aeuh->GetOffset("LastSafeZoneIndex");

					if (LastSafeZoneIndexOffset != -1)
					{
						*(int*)(__int64(aeuh) + LastSafeZoneIndexOffset) = 0;
					}
				} */
			}
		}
		else
		{
			static auto CurrentPlaylistDataOffset = GameState->GetOffset("CurrentPlaylistData", false);

			if (CurrentPlaylistDataOffset != -1)
				GameState->Get(CurrentPlaylistDataOffset) = Playlist;
		}

		if (bOnRep)
			GameState->OnRep_CurrentPlaylistInfo();
	};

	/* auto& LocalPlayers = GetLocalPlayers();

	if (LocalPlayers.Num() && LocalPlayers.Data)
	{
		LocalPlayers.Remove(0);
	} */

	static int LastNum2 = 1;

	if (AmountOfRestarts != LastNum2)
	{
		LastNum2 = AmountOfRestarts;

		LOG_INFO(LogDev, "Presetup!");

		/*

		static auto WorldManagerOffset = GameState->GetOffset("WorldManager", false);

		if (WorldManagerOffset != -1) // needed?
		{
			auto WorldManager = GameState->Get(WorldManagerOffset);

			if (WorldManager)
			{
				static auto WorldManagerStateOffset = WorldManager->GetOffset("WorldManagerState", false);

				if (WorldManagerStateOffset != -1) // needed?
				{
					enum class EFortWorldManagerState : uint8_t
					{
						WMS_Created = 0,
						WMS_QueryingWorld = 1,
						WMS_WorldQueryComplete = 2,
						WMS_CreatingNewWorld = 3,
						WMS_LoadingExistingWorld = 4,
						WMS_Running = 5,
						WMS_Failed = 6,
						WMS_MAX = 7
					};

					LOG_INFO(LogDev, "Old WorldManager State: {}", (int)WorldManager->Get<EFortWorldManagerState>(WorldManagerStateOffset));
					WorldManager->Get<EFortWorldManagerState>(WorldManagerStateOffset) = EFortWorldManagerState::WMS_Running; // needed? right time?
				}
			}
		}

		*/

		static auto CurrentPlaylistDataOffset = GameState->GetOffset("CurrentPlaylistData", false);

		if (CurrentPlaylistDataOffset != -1 || Fortnite_Version >= 6) // idk when they switched off id
		{
			auto PlaylistToUse = GetPlaylistToUse();

			if (!PlaylistToUse)
			{
				LOG_ERROR(LogPlaylist, "Failed to find playlist! Proceeding, but will probably not work as expected!");
			}
			else
			{
				if (Fortnite_Version > 4.0) // bruh
				{
					SetPlaylist(PlaylistToUse, true);

					auto CurrentPlaylist = GameState->GetCurrentPlaylist();
					LOG_INFO(LogDev, "Set playlist to {}!", CurrentPlaylist->IsValidLowLevel() ? CurrentPlaylist->GetFullName() : "Invalid");

					AI26::SetupServices(GameMode, CurrentPlaylist);

					SetupEverythingAI();
				}
			}
		}
		else
		{
			auto OldPlaylist = GetPlaylistForOldVersion();
		}

		auto Fortnite_Season = std::floor(Fortnite_Version);

		// if (false) // Manual foundation showing
		{
			if (Fortnite_Season >= 7 && Fortnite_Season <= 10)
			{
				if (Fortnite_Season == 7)
				{
					ShowFoundation(FindObject<AActor>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_POI_25x36")); // Polar Peak
					ShowFoundation(FindObject<AActor>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.ShopsNew")); // Tilted Tower Shops, is this 7.40 specific? (not on 7.20)
				}
				// not sure what other build is needed idrc
				else if (Fortnite_Season == 8 || Fortnite_Version == 9.10)
				{
					auto Volcano = FindObject<AActor>(("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_POI_50x53_Volcano"));
					ShowFoundation(Volcano);
				}

				else if (Fortnite_Season == 10)
				{
					if (Fortnite_Version >= 10.20)
					{
						auto Island = FindObject<AActor>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_StreamingTest16");
						ShowFoundation(Island);
					}
				}
			}

			if (Fortnite_Version == 17.50) {
				auto FarmAfter = FindObject<AActor>(("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.farmbase_2"));
				ShowFoundation(FarmAfter);

				auto FarmPhase = FindObject<AActor>(("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.Farm_Phase_03")); // Farm Phases (Farm_Phase_01, Farm_Phase_02 and Farm_Phase_03)
				ShowFoundation(FarmPhase);
			}

			if (Fortnite_Version == 17.40) {
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.CoralPhase_02")); // Coral Castle Phases (CoralPhase_01, CoralPhase_02 and CoralPhase_03)
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation_0")); // CoralFoundation_01
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation6")); // CoralFoundation_05
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation3")); // CoralFoundation_07
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation2_1")); // CoralFoundation_10
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation4"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.LF_Athena_16x16_Foundation5"));
			}

			if (Fortnite_Version == 17.30) {
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_Mother.Apollo_Mother.PersistentLevel.Slurpy_Phase03")); // There are 1, 2 and 3
			}

			if (Fortnite_Season == 13)
			{
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.Lobby_Foundation"));

				// SpawnIsland->RepData->Soemthing = FoundationSetup->LobbyLocation;
			}

			if (Fortnite_Version == 14.60 && Globals::bGoingToPlayEvent)
			{
				// Auto with SetDynamicFoundationEnabled
				// ShowFoundation(FindObject<AActor>(L"/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.Lobby_Foundation3")); // Aircraft Carrier
			}

			if (Fortnite_Version == 12.41)
			{
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_Athena_POI_19x19_2"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head6_18"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head5_14"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head3_8"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head_2"));
				ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head4_11"));
			}

			if (Fortnite_Version == 11.31)
			{
				// There are also christmas trees & stuff but we need to find a better way to stream that because there's a lot.

				if (false) // If the client loads this, it says the package doesnt exist...
				{
					ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_5x5_Galileo_Ferry_1"));
					ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_5x5_Galileo_Ferry_2"));
					ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_5x5_Galileo_Ferry_3"));
					ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_5x5_Galileo_Ferry_4"));
					ShowFoundation(FindObject<AActor>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_5x5_Galileo_Ferry_5"));
				}
			}

			LOG_INFO(LogDev, "Getting playlist!");
			GET_PLAYLIST(GameState);
			LOG_INFO(LogDev, "Got playlist!");

			if (CurrentPlaylist)
			{
				static auto AdditionalLevelsOffset = CurrentPlaylist->GetOffset("AdditionalLevels", false);

				if (AdditionalLevelsOffset != -1)
				{
					auto& AdditionalLevels = CurrentPlaylist->Get<TArray<TSoftObjectPtr<UWorld>>>(AdditionalLevelsOffset);

					static auto AdditionalLevelsServerOnlyOffset = CurrentPlaylist->GetOffset("AdditionalLevelsServerOnly", false);

					if (AdditionalLevelsServerOnlyOffset != -1)
					{
						TArray<TSoftObjectPtr<UWorld>>& AdditionalLevelsServerOnly = CurrentPlaylist->Get<TArray<TSoftObjectPtr<UWorld>>>(AdditionalLevelsServerOnlyOffset);
						LOG_INFO(LogPlaylist, "Loading {} playlist server levels.", AdditionalLevelsServerOnly.Num());

						for (int i = 0; i < AdditionalLevelsServerOnly.Num(); i++)
						{
							FName LevelFName = AdditionalLevelsServerOnly.at(i, GetSoftObjectSize()).SoftObjectPtr.ObjectID.AssetPathName;
							auto LevelNameStr = LevelFName.ToString();
							LOG_INFO(LogPlaylist, "Loading server level {}.", LevelNameStr);
							auto LevelNameWStr = std::wstring(LevelNameStr.begin(), LevelNameStr.end());

							GameState->AddToAdditionalPlaylistLevelsStreamed(LevelFName, true);
						} 
					}

					LOG_INFO(LogPlaylist, "Loading {} playlist levels.", AdditionalLevels.Num());

					for (int i = 0; i < AdditionalLevels.Num(); i++)
					{
						FName LevelFName = AdditionalLevels.at(i, GetSoftObjectSize()).SoftObjectPtr.ObjectID.AssetPathName;
						auto LevelNameStr = LevelFName.ToString();
						LOG_INFO(LogPlaylist, "Loading level {}.", LevelNameStr);
						auto LevelNameWStr = std::wstring(LevelNameStr.begin(), LevelNameStr.end());

						GameState->AddToAdditionalPlaylistLevelsStreamed(LevelFName);

						/*

						Alright so us calling the OnRep for the level to stream I believe is a bit scuffy, but it's fine.
						On newer versions there is another array of ULevelStreaming, and this gets used to see if all the playlist levels are visible.
						That array doesn't get filled with the OnRep as I think the array is server only.
						I am not sure if this array does anything, but theres a function that checks the array and it gets used especially in mutators.
						Funny thing, AFortGameModeAthena::ReadyToStartMatch does not return true unless all of the levels in the array is fully streamed in, but since it's empty it passes.

						*/

						// There is another array of the ULevelStreaming, and I don't think this gets filled by the OnRep (since really our way is hacky as the OnRep has the implementation)
					}


					static auto OnRep_AdditionalPlaylistLevelsStreamedFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameState.OnRep_AdditionalPlaylistLevelsStreamed");
					static auto OnFinishedStreamingAdditionalPlaylistLevelFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameState.OnFinishedStreamingAdditionalPlaylistLevel");
					static auto HandleAllPlaylistLevelsVisibleFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameState.HandleAllPlaylistLevelsVisible");

					if (OnRep_AdditionalPlaylistLevelsStreamedFn)
						GameState->ProcessEvent(OnRep_AdditionalPlaylistLevelsStreamedFn);

					if (OnFinishedStreamingAdditionalPlaylistLevelFn)
						GameState->ProcessEvent(OnFinishedStreamingAdditionalPlaylistLevelFn);

					if (HandleAllPlaylistLevelsVisibleFn)
						GameState->ProcessEvent(HandleAllPlaylistLevelsVisibleFn);

				}

				if (Fortnite_Version >= 11.00)
				{

					SetupEverythingAI();

				}
			}
		}

		if (Fortnite_Version == 7.30)
		{
			if (true) // idfk if the stage only showed on marshmello playlist
			{
				auto PleasantParkIdk = FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.PleasentParkFestivus");
				ShowFoundation(PleasantParkIdk);
			}
			else
			{
				auto PleasantParkGround = FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.PleasentParkDefault");
				ShowFoundation(PleasantParkGround);
			}
		}

		if (Fortnite_Season == 6)
		{
			if (Fortnite_Version > 6.10)
			{
				auto Lake = FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Lake1");
				auto Lake2 = FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Lake2");

				Fortnite_Version <= 6.21 ? ShowFoundation(Lake) : ShowFoundation(Lake2);
			}
			else
			{
				auto Lake = FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_StreamingTest12");
				ShowFoundation(Lake);
			}

			auto FloatingIsland = Fortnite_Version <= 6.10 ? FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_StreamingTest13") :
				FindObject<AActor>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_FloatingIsland");

			ShowFoundation(FloatingIsland);

			auto IslandScripting = ABP_IslandScripting_C::GetIslandScripting();

			if (IslandScripting)
			{
				IslandScripting->Initialize();
			}
		}

		AActor* TheBlock = FindTheBlock();

		if (TheBlock)
			ShowFoundation(TheBlock);

		static auto GameState_AirCraftBehaviorOffset = GameState->GetOffset("AirCraftBehavior", false);

		if (GameState_AirCraftBehaviorOffset != -1)
		{
			GET_PLAYLIST(GameState);

			if (CurrentPlaylist)
			{
				static auto Playlist_AirCraftBehaviorOffset = CurrentPlaylist->GetOffset("AirCraftBehavior", false);

				if (Playlist_AirCraftBehaviorOffset != -1)
				{
					GameState->Get<uint8_t>(GameState_AirCraftBehaviorOffset) = CurrentPlaylist->Get<uint8_t>(Playlist_AirCraftBehaviorOffset);
				}
			}
		}

		static auto bWorldIsReadyOffset = GameMode->GetOffset("bWorldIsReady");
		SetBitfield(GameMode->GetPtr<PlaceholderBitfield>(bWorldIsReadyOffset), 1, true); // idk when we actually set this

		// Calendar::SetSnow(1000);

		static auto DefaultRebootMachineHotfixOffset = GameState->GetOffset("DefaultRebootMachineHotfix", false);

		if (DefaultRebootMachineHotfixOffset != -1)
		{
			LOG_INFO(LogDev, "before: {}", GameState->Get<float>(DefaultRebootMachineHotfixOffset));
			GameState->Get<float>(DefaultRebootMachineHotfixOffset) = 1; // idk i dont think we need to set
		}

		LOG_INFO(LogDev, "Finished presetup!");

		Globals::bInitializedPlaylist = true;
	}

	static int LastNum6 = 1;

	if (AmountOfRestarts != LastNum6)
	{
		LastNum6 = AmountOfRestarts;

		if (Globals::bGoingToPlayEvent && DoesEventRequireLoading())
		{
			bool bb;
			LoadEvent(&bb);

			if (!bb)
				LastNum6 = -1;
		}
	}

	static int LastNum5 = 1;

	if (AmountOfRestarts != LastNum5 && LastNum6 == AmountOfRestarts) // Make sure we loaded the event successfully.
	{
		LastNum5 = AmountOfRestarts;

		if (Globals::bGoingToPlayEvent)
		{
			bool bb;
			CallOnReadys(&bb);

			if (!bb)
				LastNum5 = -1;
		}
	}

	constexpr bool bIsAthenaMap = true;

	if (bIsAthenaMap)
	{
		static auto FortPlayerStartCreativeClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStartCreative");
		static auto FortPlayerStartWarmupClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStartWarmup");
		TArray<AActor*> Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Globals::bCreative ? FortPlayerStartCreativeClass : FortPlayerStartWarmupClass);

		int ActorsNum = Actors.Num();

		Actors.Free();

		if (ActorsNum == 0)
		{
			// LOG_INFO(LogDev, "No Actors!");
			return false;
		}
	}
	
	// I don't think this map info check is proper.. We can loop through the Actors in the World's PersistentLevel and check if there is a MapInfo, if there is then we can wait, else don't.

	auto MapInfo = GameState->GetMapInfo();

	if (Engine_Version >= 421 // todo recheck this version 
		&& (bIsAthenaMap ? !MapInfo : false)
		)
		return false;

	static int LastNum = 1;

	if (AmountOfRestarts != LastNum)
	{
		LastNum = AmountOfRestarts;

		LOG_INFO(LogDev, "Initializing!");

		if (Fortnite_Version >= 3.5 && Fortnite_Version <= 4) // todo check 3.4
		{
			SetPlaylist(GetPlaylistToUse(), true);
			SetupEverythingAI();
		}

		LOG_INFO(LogDev, "GameMode 0x{:x}", __int64(GameMode));

		bool bShouldSkipAircraft = false;

		GET_PLAYLIST(GameState);

		if (CurrentPlaylist)
		{
			static auto bSkipAircraftOffset = CurrentPlaylist->GetOffset("bSkipAircraft", false);

			if (bSkipAircraftOffset != -1)
				bShouldSkipAircraft = CurrentPlaylist->Get<bool>(bSkipAircraftOffset);
		}

		float Duration = bShouldSkipAircraft ? 0 : 100000;
		float EarlyDuration = Duration;

		float TimeSeconds = GameState->GetServerWorldTimeSeconds(); // UGameplayStatics::GetTimeSeconds(GetWorld());

		Warmup::Set(GameMode, GameState, TimeSeconds, TimeSeconds + Duration, Duration, EarlyDuration);

		static auto GameSessionOffset = GameMode->GetOffset("GameSession");
		auto GameSession = GameMode->Get<AActor*>(GameSessionOffset);

		static auto MaxPlayersOffset = GameSession->GetOffset("MaxPlayers");
		GameSession->Get<int>(MaxPlayersOffset) = 100;

		GameState->OnRep_CurrentPlaylistInfo(); // ?
		
		// Calendar::SetSnow(1000);

		static auto bAlwaysDBNOOffset = GameMode->GetOffset("bAlwaysDBNO");
		// GameMode->Get<bool>(bAlwaysDBNOOffset) = true;
		
		static auto GameState_AirCraftBehaviorOffset = GameState->GetOffset("AirCraftBehavior", false);

		if (GameState_AirCraftBehaviorOffset != -1)
		{
			if (CurrentPlaylist)
			{
				static auto Playlist_AirCraftBehaviorOffset = CurrentPlaylist->GetOffset("AirCraftBehavior", false);

				if (Playlist_AirCraftBehaviorOffset != -1)
				{
					GameState->Get<uint8_t>(GameState_AirCraftBehaviorOffset) = CurrentPlaylist->Get<uint8_t>(Playlist_AirCraftBehaviorOffset);
				}
			}
		}

		LOG_INFO(LogDev, "Initialized!");
	}

	static auto TeamsOffset = GameState->GetOffset("Teams");
	auto& Teams = GameState->Get<TArray<UObject*>>(TeamsOffset);

	if (Teams.Num() <= 0)
		return false;

	static int LastNum3 = 1;

	if (AmountOfRestarts != LastNum3)
	{
		// 26.x: don't open the port until the server is truly ready. Joining while it was still loading or freeing
		// leftover objects crashed it in the loot setup, so wait for loading to settle (IsServerReadyForPlayers),
		// collect garbage, and build the loot tables first. Nothing listens before that, so early joins just fail.
		if (HasServerFixes())
			Net26::DisableServerStreaming();

		if (HasServerFixes() && !IsServerReadyForPlayers(AmountOfRestarts))
			return false;

		LastNum3 = AmountOfRestarts;
		++Globals::AmountOfListens;

		if (HasServerFixes())
		{
			UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), L"obj gc", nullptr);
			LOG_INFO(LogNet, "Garbage collected; gathering loot tables before listening.");
			PickLootDrops(UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaFloorLoot"), GameState->GetWorldLevel(), -1, false);
			LOG_INFO(LogNet, "Loot tables ready.");
			AI26::LogStatus();
		}

		LOG_INFO(LogNet, "Attempting to listen!");

		GetWorld()->Listen();

		static auto WarmupRequiredPlayerCountOffset = GameMode->GetOffset("WarmupRequiredPlayerCount");
		GameMode->Get<int>(WarmupRequiredPlayerCountOffset) = WarmupRequiredPlayerCount;

		LOG_INFO(LogNet, "WorldLevel {}", GameState->GetWorldLevel());

#ifndef ABOVE_S20
		if (Globals::AmountOfListens == 1) // we only want to do this one time.
		{
			if (bEnableRebooting)
			{
				auto GameSessionDedicatedAthenaPatch = Memcury::Scanner::FindPattern("3B 41 38 7F ? 48 8B D0 48 8B 41 30 4C 39 04 D0 75 ? 48 8D 96", false).Get(); // todo check this sig more

				if (GameSessionDedicatedAthenaPatch)
				{
					PatchBytes(GameSessionDedicatedAthenaPatch, { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
				}
				else
				{
					auto S19Patch = Memcury::Scanner::FindPattern("74 1A 48 8D 97 ? ? ? ? 49 8B CF E8 ? ? ? ? 88 87 ? ? ? ? E9", false).Get();
					
					if (S19Patch)
					{
						PatchByte(S19Patch, 0x75);
					}
					else
					{
						auto S18Patch = Memcury::Scanner::FindPattern("75 02 33 F6 41 BE ? ? ? ? 48 85 F6 74 17 48 8D 93").Get();

						if (S18Patch)
						{
							PatchByte(S18Patch, 0x74);
						}
					}
				}

				if (bEnableRebooting)
				{
					HookInstruction(Addresses::RebootingDelegate, (PVOID)ABuildingGameplayActorSpawnMachine::RebootingDelegateHook, "/Script/Engine.PlayerController.SetVirtualJoystickVisibility", ERelativeOffsets::LEA, FindObject("/Script/FortniteGame.Default__BuildingGameplayActorSpawnMachine"));
				}

				LOG_INFO(LogDev, "Patched GameSession!");
			}
		}

		if (auto TeamsArrayContainer = GameState->GetTeamsArrayContainer())
		{
			GET_PLAYLIST(GameState);

			int AllTeamsNum = Teams.Num(); // CurrentPlaylist ? 

			LOG_INFO(LogDev, "AllTeamsNum: {}", AllTeamsNum);

			// We aren't "freeing", it's just not zero'd I guess?

			LOG_INFO(LogDev, "TeamsArrayContainer->TeamsArray.Num() Before: {}", TeamsArrayContainer->TeamsArray.Num());
			LOG_INFO(LogDev, "TeamsArrayContainer->SquadsArray.Num() Before: {}", TeamsArrayContainer->SquadsArray.Num());

			/*
			if (TeamsArrayContainer->TeamsArray.Num() != AllTeamsNum)
			{
				LOG_INFO(LogDev, "Filling TeamsArray!");
				TeamsArrayContainer->TeamsArray.Free();
				TeamsArrayContainer->TeamsArray.AddUninitialized(AllTeamsNum);
			}

			if (TeamsArrayContainer->SquadsArray.Num() != AllTeamsNum)
			{
				LOG_INFO(LogDev, "Filling SquadsArray!");
				TeamsArrayContainer->SquadsArray.Free();
				TeamsArrayContainer->SquadsArray.AddUninitialized(AllTeamsNum);
			}
			*/

			for (int i = 0; i < TeamsArrayContainer->TeamsArray.Num(); i++)
			{
				TeamsArrayContainer->TeamsArray.at(i).Free();
			}

			for (int i = 0; i < TeamsArrayContainer->SquadsArray.Num(); i++)
			{
				TeamsArrayContainer->SquadsArray.at(i).Free();
			}

			TeamsArrayContainer->TeamIndexesArray.Free();

			for (int i = 0; i < TeamsArrayContainer->TeamsArray.Num(); i++)
			{
				TeamsArrayContainer->TeamIndexesArray.Add(INT_MAX); // Bro what
			}

			TeamsArrayContainer->SquadIdsArray.Free();

			for (int i = 0; i < TeamsArrayContainer->SquadsArray.Num(); i++)
			{
				TeamsArrayContainer->SquadIdsArray.Add(INT_MAX); // Bro what
			}
		}

		auto AllRebootVans = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingGameplayActorSpawnMachine::StaticClass());

		for (int i = 0; i < AllRebootVans.Num(); i++)
		{
			auto CurrentRebootVan = (ABuildingGameplayActorSpawnMachine*)AllRebootVans.at(i);
			static auto FortPlayerStartClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStart");
			CurrentRebootVan->GetResurrectLocation() = CurrentRebootVan->GetClosestActor(FortPlayerStartClass, 450);
		}

		AllRebootVans.Free();

		if (AmountOfBotsToSpawn != 0)
		{
			Bots::SpawnBotsAtPlayerStarts(AmountOfBotsToSpawn);
		}

		if (std::floor(Fortnite_Version) == 5)
		{
			auto NewFn = FindObject<UFunction>(L"/Game/Athena/Prototype/Blueprints/Cube/CUBE.CUBE_C.New");

			if (NewFn && (Fortnite_Version == 5.30 ? !Globals::bGoingToPlayEvent : true))
			{
				auto Loader = GetEventLoader("/Game/Athena/Prototype/Blueprints/Cube/CUBE.CUBE_C");

				LOG_INFO(LogDev, "Loader: {}", __int64(Loader));

				if (Loader)
				{
					int32 NewParam = 1;
					// Loader->ProcessEvent(NextFn, &NewParam);
					Loader->ProcessEvent(NewFn, &NewParam);
				}
			}
		}

		std::vector<std::string> WorldNamesToStreamAllFoundationsIn; // wtf

		if (Fortnite_Version == 6.21)
		{
			WorldNamesToStreamAllFoundationsIn.push_back("/Temp/Game/Athena/Maps/POI/Athena_POI_Lake_002_5d9a86c8.Athena_POI_Lake_002:PersistentLevel.");
		}

		if (Fortnite_Version == 7.30)
		{
			// idk what one we actually need
			WorldNamesToStreamAllFoundationsIn.push_back("/Temp/Game/Athena/Maps/POI/Athena_POI_CommunityPark_003_77acf920");
			WorldNamesToStreamAllFoundationsIn.push_back("/Temp/Game/Athena/Maps/POI/Athena_POI_CommunityPark_003_M_5c711338");
		}

		static auto PawnClass = FindObject<UClass>(L"/Game/Athena/PlayerPawn_Athena.PlayerPawn_Athena_C");
		static auto DefaultPawnClassOffset = GameMode->GetOffset("DefaultPawnClass");
		GameMode->Get<UClass*>(DefaultPawnClassOffset) = PawnClass; // I think it would be better if we didn't talk about this.

		if (WorldNamesToStreamAllFoundationsIn.size() > 0)
		{
			auto ObjectNum = ChunkedObjects ? ChunkedObjects->Num() : UnchunkedObjects ? UnchunkedObjects->Num() : 0;

			for (int i = 0; i < ObjectNum; i++)
			{
				auto CurrentObject = GetObjectByIndex(i);

				if (!CurrentObject)
					continue;

				static auto BuildingFoundationClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingFoundation");

				if (!CurrentObject->IsA(BuildingFoundationClass))
					continue;

				auto CurrentObjectFullName = CurrentObject->GetFullName(); // We can do GetPathName() and starts with but eh.

				for (int z = 0; z < WorldNamesToStreamAllFoundationsIn.size(); z++)
				{
					if (CurrentObject->GetFullName().contains(WorldNamesToStreamAllFoundationsIn.at(z)))
					{
						// I think we only have to set bServerStreamedInLevel.
						ShowFoundation((AActor*)CurrentObject);
						continue;
					}
				}
			}
		}

#endif
		if (Engine_Version >= 500)
		{
			GameState->Get<float>("DefaultParachuteDeployTraceForGroundDistance") = 10000;
		}

		UptimeWebHook.send_message(std::format("Server up! {} {}", Fortnite_Version, PlaylistName)); // PlaylistName sometimes isn't always what we use!

		static auto ReplicationDriverOffset = GetWorld()->GetNetDriver()->GetOffset("ReplicationDriver", false); // If netdriver is null the world blows up

		Globals::bShouldUseReplicationGraph = (!(ReplicationDriverOffset == -1 || Fortnite_Version >= 20))
			&& Fortnite_Version != 3.3; // RepGraph is half implemented

		LOG_INFO(LogDev, "bShouldUseReplicationGraph: {}", Globals::bShouldUseReplicationGraph);

		if (Engine_Version >= 500)
		{
			// World partition: with server streaming on, the server only loads cells near its streaming sources, so
			// in the match the trees/rocks/chests a player hits often don't exist on the server (hits do nothing,
			// "level is not visible on server"). Load everything on the server instead, like a classic dedicated server.
			for (auto Command : { L"wp.Runtime.EnableServerStreaming 0", L"wp.Runtime.EnableServerStreamingOut 0" })
				UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), Command, nullptr);

			// On 26.30 the setting is read only, so the game still unloads the cells away from players and bots.
			LOG_INFO(LogDev, "World partition: asked the game to turn server streaming off (26.30 refuses, see its log).");
		}

		Globals::bStartedListening = true;
	}

	bool Ret = false;

	if (Engine_Version >= 424) // returning true is stripped on c2+
	{
		static auto WarmupRequiredPlayerCountOffset = GameMode->GetOffset("WarmupRequiredPlayerCount");

		if (TestMode::CanStart() || GameState->GetPlayersLeft() >= GameMode->Get<int>(WarmupRequiredPlayerCountOffset))
		{
			// if (MapInfo)
			{
				// static auto FlightInfosOffset = MapInfo->GetOffset("FlightInfos");

				// if (MapInfo->Get<TArray<__int64>>(FlightInfosOffset).ArrayNum > 0)
				{
					// LOG_INFO(LogDev, "ReadyToStartMatch Return Address: 0x{:x}", __int64(_ReturnAddress()) - __int64(GetModuleHandleW(0)));
					Ret = true;
				}
			}
		}
	}

	if (!Ret)
		Ret = Athena_ReadyToStartMatchOriginal(GameMode);

	if (Ret)
	{
		LOG_INFO(LogDev, "Athena_ReadyToStartMatchOriginal RET!"); // if u dont see this, not good
	}

	return Ret;
}

void AFortGameModeAthena::TickGamePhase26()
{
	if (Engine_Version < 500 || Fortnite_Version < 25) // 25.30 has the component too
		return;

	auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
	auto GameState = GameMode ? Cast<AFortGameStateAthena>(GameMode->GetGameState()) : nullptr;

	if (!GameState)
		return;

	auto PhaseLogic = GameState->GetGamePhaseLogic();

	if (!PhaseLogic)
		return;

	static int GamePhaseOffset = PhaseLogic->GetOffset("GamePhase", false);
	static int GamePhaseStepOffset = PhaseLogic->GetOffset("GamePhaseStep", false);

	static bool bLogged = false;

	if (!bLogged)
	{
		bLogged = true;
		LOG_INFO(LogDev, "GamePhaseLogic: GamePhase offset 0x{:x}, GamePhaseStep offset 0x{:x}", GamePhaseOffset, GamePhaseStepOffset);
	}

	if (GamePhaseOffset == -1)
		return;

	auto& GamePhase = PhaseLogic->Get<uint8>(GamePhaseOffset);

	if (GamePhase != (uint8)EAthenaGamePhase::Setup)
		return;

	// Only leave Setup once a real player is connected (the client shows "Gamestate is in setup phase" until then).
	if (GetWorld()->GetNetDriver()->GetClientConnections().Num() <= 0 && !TestMode::IsOn())
		return;

	// The playlist is set before game features/content bundles are registered, so on the server its plugin list
	// comes up empty and TacticalSprint/Stamina etc. never activate (no sprint/jump, client corrections).
	// Run the playlist OnRep again now that everything is registered.
	static bool bReloadedPlaylist = false;

	if (!bReloadedPlaylist)
	{
		bReloadedPlaylist = true;
		LOG_INFO(LogDev, "Re-running OnRep_CurrentPlaylistInfo so the playlist's game features activate.");
		GameState->OnRep_CurrentPlaylistInfo();
	}

	static bool bTriedWorldReady = false;

	if (!bTriedWorldReady)
	{
		bTriedWorldReady = true;

		alignas(16) uint8 Params[0x100] = {};

		if (auto OnWorldReadyFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic.OnWorldReady"))
		{
			LOG_INFO(LogDev, "Calling GamePhaseLogic.OnWorldReady.");
			PhaseLogic->ProcessEvent(OnWorldReadyFn, Params);
		}
		else if (auto GameModeOnWorldReadyFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameModeAthena.OnWorldReady"))
		{
			LOG_INFO(LogDev, "Calling FortGameModeAthena.OnWorldReady.");
			GameMode->ProcessEvent(GameModeOnWorldReadyFn, Params);
		}

		if (GamePhase != (uint8)EAthenaGamePhase::Setup)
		{
			LOG_INFO(LogDev, "OnWorldReady moved the game to phase {}.", (int)GamePhase);
			return;
		}
	}

	// Fallback: move to Warmup ourselves and fire the OnReps so listeners (UI, loading screen) update.
	LOG_INFO(LogDev, "Game still in Setup with players connected, forcing Warmup.");

	GamePhase = (uint8)EAthenaGamePhase::Warmup;

	if (GamePhaseStepOffset != -1)
		PhaseLogic->Get<uint8>(GamePhaseStepOffset) = (uint8)EAthenaGamePhaseStep::Warmup;

	alignas(16) uint8 OnRepParams[0x20] = {};
	OnRepParams[0] = (uint8)EAthenaGamePhase::Setup;

	if (auto OnRep_GamePhaseFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic.OnRep_GamePhase"))
		PhaseLogic->ProcessEvent(OnRep_GamePhaseFn, OnRepParams);

	if (auto OnRep_GamePhaseStepFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic.OnRep_GamePhaseStep"))
	{
		alignas(16) uint8 StepParams[0x20] = {};
		PhaseLogic->ProcessEvent(OnRep_GamePhaseStepFn, StepParams);
	}

}

int AFortGameModeAthena::Athena_PickTeamHook(AFortGameModeAthena* GameMode, uint8 preferredTeam, AActor* Controller)
{
#if 0
	static int bruh = 3;
	return bruh++;
#endif
	bool bIsBot = false;

	auto PlayerState = ((APlayerController*)Controller)->GetPlayerState();

	if (!PlayerState)
	{
		LOG_ERROR(LogGame, "Player has no playerstate!");
		return 0;
	}

	if (PlayerState)
	{
		bIsBot = PlayerState->IsBot();
	}

	// VERY BASIC IMPLEMENTATION

	// LOG_INFO(LogTeams, "PickTeam called!");

	auto GameState = Cast<AFortGameStateAthena>(GameMode->GetGameState());

	static auto CurrentPlaylistDataOffset = GameState->GetOffset("CurrentPlaylistData", false);

	UFortPlaylist* Playlist = nullptr;

	bool bVersionHasPlaylist = false;

	if (CurrentPlaylistDataOffset != -1 || Fortnite_Version >= 6)
	{
		bVersionHasPlaylist = true;
		Playlist = CurrentPlaylistDataOffset == -1 && Fortnite_Version < 6 ? nullptr : GameState->GetCurrentPlaylist();
	}

	static int DefaultFirstTeam = 3;

	bool bShouldSpreadTeams = false;

	if (Playlist)
	{
		static auto bIsLargeTeamGameOffset = Playlist->GetOffset("bIsLargeTeamGame");
		bool bIsLargeTeamGame = Playlist->Get<bool>(bIsLargeTeamGameOffset);
		bShouldSpreadTeams = bIsLargeTeamGame;
	}

	// bShouldSpreadTeams = true;

	static int CurrentTeamMembers = 0; // bad
	static int Current = DefaultFirstTeam;
	static int NextTeamIndex = DefaultFirstTeam;

	// The game keeps a team's number in one byte, and 255 means none. With a raised bot cap, the bots past that join other bots'
	// teams, and the last numbers stay free for players.
	constexpr int LastBotTeam = 246, LastTeam = 254;
	static std::vector<int> BotTeams;
	static size_t SharedTeams = 0;

	static int LastNum = 1;

	if (Globals::AmountOfListens != LastNum)
	{
		LastNum = Globals::AmountOfListens;

		BotTeams.clear();
		SharedTeams = 0;
		Current = DefaultFirstTeam;
		NextTeamIndex = DefaultFirstTeam;
		CurrentTeamMembers = 0;
	}

	// std::cout << "Dru!\n";

	int MaxSquadSize = 1;
	int TeamsNum = 0;

	if (bVersionHasPlaylist)
	{
		if (!Playlist)
		{
			CurrentTeamMembers = 0;
			// LOG_INFO(LogTeams, "Player is going on team {} with {} members (No Playlist).", Current, CurrentTeamMembers);
			CurrentTeamMembers++;
			return Current++;
		}

		static auto MaxSquadSizeOffset = Playlist->GetOffset("MaxSquadSize");
		MaxSquadSize = Playlist->Get<int>(MaxSquadSizeOffset);

		static auto bShouldSpreadTeamsOffset = Playlist->GetOffset("bShouldSpreadTeams", false);

		if (bShouldSpreadTeamsOffset != -1)
		{
			// bShouldSpreadTeams = Playlist->Get<bool>(bShouldSpreadTeamsOffset);
		}

		static auto MaxTeamCountOffset = Playlist->GetOffset("MaxTeamCount", false);

		if (MaxTeamCountOffset != -1)
			TeamsNum = Playlist->Get<int>(MaxTeamCountOffset);
	}
	else
	{
		auto OldPlaylist = GetPlaylistForOldVersion();
		MaxSquadSize = OldPlaylist == EFortAthenaPlaylist::AthenaSolo ? 1
			: OldPlaylist == EFortAthenaPlaylist::AthenaDuo ? 2
			: OldPlaylist == EFortAthenaPlaylist::AthenaSquad ? 4
			: 1;

		TeamsNum = 100;
	}

	// LOG_INFO(LogTeams, "Before team assigning NextTeamIndex: {} CurrentTeamMembers: {}", NextTeamIndex, CurrentTeamMembers);

	if (bIsBot && !bShouldSpreadTeams && !BotTeams.empty() && NextTeamIndex >= LastBotTeam && CurrentTeamMembers >= MaxSquadSize)
	{
		int Shared = BotTeams[SharedTeams++ % BotTeams.size()];
		LOG_INFO(LogTeams, "No team numbers left for bots, this one joins team {}.", Shared);
		return Shared;
	}

	if (!bShouldSpreadTeams)
	{
		if (CurrentTeamMembers >= MaxSquadSize)
		{
			NextTeamIndex = (std::min)(NextTeamIndex + 1, LastTeam);
			CurrentTeamMembers = 0;
		}
	}
	else
	{
		// Basically, this goes through all the teams, and whenever we hit the last team, we go back to the first.

		auto Idx = NextTeamIndex - 2; // 1-100

		if (CurrentTeamMembers >= 1) // We spread every player.
		{
			if (Idx >= TeamsNum)
				NextTeamIndex = DefaultFirstTeam;
			else
				NextTeamIndex++;

			CurrentTeamMembers = 0;
		}
	}

	LOG_INFO(LogTeams, "Spreading Teams {} Player is going on team {}/{} with {} members.", bShouldSpreadTeams, NextTeamIndex - 2, TeamsNum, CurrentTeamMembers);

	CurrentTeamMembers++;

	if (bIsBot && MaxSquadSize == 1)
		BotTeams.push_back(NextTeamIndex);

	auto PlayerStateObjectItem = GetItemByIndex(PlayerState->InternalIndex);

	TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState{};
	WeakPlayerState.ObjectIndex = PlayerState->InternalIndex;
	WeakPlayerState.ObjectSerialNumber = PlayerStateObjectItem ? PlayerStateObjectItem->SerialNumber : 0;

	if (PlayerStateObjectItem)
	{
		if (auto TeamsArrayContainer = GameState->GetTeamsArrayContainer())
		{
			TArray<TWeakObjectPtr<AFortPlayerStateAthena>>* TeamArray = TeamsArrayContainer->TeamsArray.IsValidIndex(NextTeamIndex) ? TeamsArrayContainer->TeamsArray.AtPtr(NextTeamIndex) : nullptr;
			LOG_INFO(LogDev, "TeamsArrayContainer->TeamsArray.Num(): {}", TeamsArrayContainer->TeamsArray.Num());

			if (TeamArray)
			{
				LOG_INFO(LogDev, "TeamArray.Num(): {}", TeamArray->Num());
				TeamArray->Add(WeakPlayerState);
			}
		}
	}

	return NextTeamIndex;
}

// The loot, vehicles and map pieces of a match. The first player to arrive sets it off, or a test match without players (botmatch.h).
static void SetUpMatchOnce(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState)
{
	// if (Engine_Version < 427)
	{
		static int LastNum69 = 19451;

		if (LastNum69 != Globals::AmountOfListens)
		{
			LastNum69 = Globals::AmountOfListens;

			static auto BGAClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			UObject* OverrideBattleBusSkin = nullptr;
			UClass* OverrideSupplyDropClass = LoadObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop.AthenaSupplyDrop_C", BGAClass); // wrong for some builds but its ok

			if (Fortnite_Version == 1.11 || Fortnite_Version == 7.30 || Fortnite_Version == 11.31 || Fortnite_Version == 15.10 || Fortnite_Version == 19.10)
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_WinterBus.BBID_WinterBus"); // Winterfest
				OverrideSupplyDropClass = LoadObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_Holiday.AthenaSupplyDrop_Holiday_C", BGAClass);
			}
			else if (Fortnite_Version == 5.10 || Fortnite_Version == 9.41 || Fortnite_Version == 14.20 || Fortnite_Version == 18.00)
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus2nd.BBID_BirthdayBus2nd"); // Birthday
				OverrideSupplyDropClass = LoadObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_BDay.AthenaSupplyDrop_BDay_C", BGAClass);
			}
			else if (Fortnite_Version == 1.8 || Fortnite_Version == 6.20 || Fortnite_Version == 6.21 || Fortnite_Version == 11.10 || Fortnite_Version == 14.40 || Fortnite_Version == 18.21)
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_HalloweenBus.BBID_HalloweenBus"); // Fortnitemares
			}
			else if (Fortnite_Version >= 12.30 && Fortnite_Version <= 12.61)
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_DonutBus.BBID_DonutBus"); // Deadpool
				OverrideSupplyDropClass = LoadObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_Donut.AthenaSupplyDrop_Donut_C", BGAClass);
			}
			else if (Fortnite_Version == 9.30)
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_WorldCupBus.BBID_WorldCupBus"); // World Cup
			}
			else if (Fortnite_Version == 14.30) 
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade1.BBID_BusUpgrade1");
			}
			else if (Fortnite_Version == 14.50) 
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade2.BBID_BusUpgrade2");
			}
			else if (Fortnite_Version == 14.60) 
			{
				OverrideBattleBusSkin = FindObject(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade3.BBID_BusUpgrade3");
			}			

			if (OverrideBattleBusSkin)
				GameMode->OverrideBattleBus(GameState, OverrideBattleBusSkin);

			GameMode->OverrideSupplyDrop(GameState, OverrideSupplyDropClass);

			// is there spawn percentage for vending machines?

			bool bShouldDestroyVendingMachines = Fortnite_Version < 3.4 || Engine_Version >= 424;

			if (!bShouldDestroyVendingMachines)
			{
				if (Globals::bFillVendingMachines)
					FillVendingMachines();
			}
			else
			{
				auto VendingMachineClass = FindObject<UClass>("/Game/Athena/Items/Gameplay/VendingMachine/B_Athena_VendingMachine.B_Athena_VendingMachine_C");
				auto AllVendingMachines = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VendingMachineClass);

				for (int i = 0; i < AllVendingMachines.Num(); i++)
				{
					auto VendingMachine = (ABuildingItemCollectorActor*)AllVendingMachines.at(i);

					if (!VendingMachine)
						continue;

					VendingMachine->K2_DestroyActor();
				}

				AllVendingMachines.Free();
			}

			if (Fortnite_Version < 19) // fr idk what i did too lazy to debug
				SpawnBGAs();

			// Handle spawn rate

			auto MapInfo = GameState->GetMapInfo();

			if (MapInfo)
			{
				if (Fortnite_Version >= 3.3)
				{
					MapInfo->SpawnLlamas();
				}

				if (false)
				{
					float AmmoBoxMinSpawnPercent = UDataTableFunctionLibrary::EvaluateCurveTableRow(
						MapInfo->GetAmmoBoxMinSpawnPercent()->GetCurve().CurveTable, MapInfo->GetAmmoBoxMinSpawnPercent()->GetCurve().RowName, 0
					);

					float AmmoBoxMaxSpawnPercent = UDataTableFunctionLibrary::EvaluateCurveTableRow(
						MapInfo->GetAmmoBoxMaxSpawnPercent()->GetCurve().CurveTable, MapInfo->GetAmmoBoxMaxSpawnPercent()->GetCurve().RowName, 0
					);

					LOG_INFO(LogDev, "AmmoBoxMinSpawnPercent: {} AmmoBoxMaxSpawnPercent: {}", AmmoBoxMinSpawnPercent, AmmoBoxMaxSpawnPercent);

					std::random_device AmmoBoxRd;
					std::mt19937 AmmoBoxGen(AmmoBoxRd());
					std::uniform_int_distribution<> AmmoBoxDis(AmmoBoxMinSpawnPercent * 100, AmmoBoxMaxSpawnPercent * 100 + 1); // + 1 ?

					float AmmoBoxSpawnPercent = AmmoBoxDis(AmmoBoxGen);

					GameMode->HandleSpawnRateForActorClass(MapInfo->GetAmmoBoxClass(), AmmoBoxSpawnPercent);
				}
			}

#if 1
			auto SpawnIsland_FloorLoot = FindObject<UClass>(L"/Game/Athena/Environments/Blueprints/Tiered_Athena_FloorLoot_Warmup.Tiered_Athena_FloorLoot_Warmup_C");
			auto BRIsland_FloorLoot = FindObject<UClass>(L"/Game/Athena/Environments/Blueprints/Tiered_Athena_FloorLoot_01.Tiered_Athena_FloorLoot_01_C");

			TArray<AActor*> SpawnIsland_FloorLoot_Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), SpawnIsland_FloorLoot);
			TArray<AActor*> BRIsland_FloorLoot_Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BRIsland_FloorLoot);

			LOG_INFO(LogDev, "Spawning floor loot ({} warmup, {} island)!", SpawnIsland_FloorLoot_Actors.Num(), BRIsland_FloorLoot_Actors.Num());

			auto SpawnIslandTierGroup = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaFloorLoot_Warmup");
			auto BRIslandTierGroup = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaFloorLoot");

			uint8 SpawnFlag = EFortPickupSourceTypeFlag::GetContainerValue();

			bool bDestroyFloorLootActor = false;
			bool bPrintWarmup = bDebugPrintFloorLoot;

			for (int i = 0; i < SpawnIsland_FloorLoot_Actors.Num(); ++i)
			{
				ABuildingContainer* CurrentActor = (ABuildingContainer*)SpawnIsland_FloorLoot_Actors.at(i);
				auto Location = CurrentActor->GetActorLocation() + CurrentActor->GetActorForwardVector() * CurrentActor->GetLootSpawnLocation_Athena().X + CurrentActor->GetActorRightVector() * CurrentActor->GetLootSpawnLocation_Athena().Y + CurrentActor->GetActorUpVector() * CurrentActor->GetLootSpawnLocation_Athena().Z;

				std::vector<LootDrop> LootDrops = PickLootDrops(SpawnIslandTierGroup, GameState->GetWorldLevel(), -1, bPrintWarmup);

				for (LootDrop& LootDrop : LootDrops)
				{
					PickupCreateData CreateData;
					CreateData.bToss = true;
					CreateData.ItemEntry = LootDrop.ItemEntry;
					CreateData.SpawnLocation = Location;
					CreateData.SourceType = SpawnFlag;
					CreateData.bRandomRotation = true;
					CreateData.bShouldFreeItemEntryWhenDeconstructed = true;

					auto Pickup = AFortPickup::SpawnPickup(CreateData);
				}

				if (!bDestroyFloorLootActor)
					CurrentActor->K2_DestroyActor();
			}

			bool bPrintIsland = bDebugPrintFloorLoot;

			int spawned = 0, IslandDrops = 0, IslandPickups = 0;

			for (int i = 0; i < BRIsland_FloorLoot_Actors.Num(); ++i)
			{
				ABuildingContainer* CurrentActor = (ABuildingContainer*)BRIsland_FloorLoot_Actors.at(i);
				spawned++;

				// LOG_INFO(LogDev, "Test: {}", CurrentActor->GetSearchLootTierGroup().ToString());

				auto Location = CurrentActor->GetActorLocation() + CurrentActor->GetActorForwardVector() * CurrentActor->GetLootSpawnLocation_Athena().X + CurrentActor->GetActorRightVector() * CurrentActor->GetLootSpawnLocation_Athena().Y + CurrentActor->GetActorUpVector() * CurrentActor->GetLootSpawnLocation_Athena().Z;

				std::vector<LootDrop> LootDrops = PickLootDrops(BRIslandTierGroup, GameState->GetWorldLevel(), -1, bPrintIsland);

				for (auto& LootDrop : LootDrops)
				{
					PickupCreateData CreateData;
					CreateData.bToss = true;
					CreateData.ItemEntry = LootDrop.ItemEntry;
					CreateData.SpawnLocation = Location;
					CreateData.SourceType = SpawnFlag;
					CreateData.bRandomRotation = true;
					CreateData.bShouldFreeItemEntryWhenDeconstructed = true;

					auto Pickup = AFortPickup::SpawnPickup(CreateData);
					++IslandDrops;
					IslandPickups += Pickup != nullptr;
				}

				if (!bDestroyFloorLootActor)
					CurrentActor->K2_DestroyActor();
			}

			LOG_INFO(LogDev, "Island floor loot: {} places, {} drops, {} pickups spawned.", spawned, IslandDrops, IslandPickups);

			if (spawned > 0 && IslandDrops == 0) // Roll once more and log each step.
				PickLootDrops(BRIslandTierGroup, GameState->GetWorldLevel(), -1, true);

			SpawnIsland_FloorLoot_Actors.Free();
			BRIsland_FloorLoot_Actors.Free();

#if 0
			if (Fortnite_Version >= 23) // Partitioning real
			{
				auto& StreamingLevels = GetWorld()->GetStreamingLevels();

				for (int i = 0; i < StreamingLevels.Num(); ++i)
				{
					auto StreamingLevel = StreamingLevels.At(i);

					static auto SetIsRequestingUnloadAndRemovalFn = FindObject<UFunction>(L"/Script/Engine.LevelStreaming.SetIsRequestingUnloadAndRemoval");
					static auto SetShouldBeLoadedFn = FindObject<UFunction>(L"/Script/Engine.LevelStreaming.SetShouldBeLoaded");
					static auto SetShouldBeVisibleFn = FindObject<UFunction>(L"/Script/Engine.LevelStreaming.SetShouldBeVisible");

					bool bTrue = true;
					bool bFalse = false;

					StreamingLevel->ProcessEvent(SetShouldBeLoadedFn, &bTrue);
					StreamingLevel->ProcessEvent(SetShouldBeVisibleFn, &bTrue);
					StreamingLevel->ProcessEvent(SetIsRequestingUnloadAndRemovalFn, &bFalse);
				}
			}
#endif

			LOG_INFO(LogDev, "Spawned loot!");
#endif
		}
	}

	if (Engine_Version >= 423 && Fortnite_Version <= 12.61) // 423+ we need to spawn manually and vehicle sync doesn't work on >S13.
	{
		static int LastNum420 = 114;

		if (LastNum420 != Globals::AmountOfListens)
		{
			LastNum420 = Globals::AmountOfListens;

			SpawnVehicles2();
		}
	}
}

void SetUpMatchWithoutPlayers()
{
	if (auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode()))
		SetUpMatchOnce(GameMode, GameMode->GetGameStateAthena());
}

// 30.00's game no longer makes a player's inventory when it hosts (27.11's did, 28.00's isn't known yet, so there we look too). Without one the player's game never finishes
// spawning: "ClientRestart_Implementation failed because WorldInventory is invalid", so no items and no movement.
static void MakeMissingInventory(AFortPlayerController* PlayerController)
{
	if (Fortnite_Version < 28 || !PlayerController)
		return;

	if (PlayerController->GetWorldInventory())
	{
		LOG_INFO(LogDev, "Inventory: the player already has one.");
		return;
	}

	static auto FortInventoryClass = FindObject<UClass>(L"/Script/FortniteGame.FortInventory");
	auto Inventory = GetWorld()->SpawnActor<AFortInventory>(FortInventoryClass, FTransform{}, 
		CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn, false, PlayerController));

	if (!Inventory)
	{
		LOG_ERROR(LogDev, "Inventory: could not make one for the player.");
		return;
	}

	Inventory->GetInventoryType() = EFortInventoryType::World;

	// On 30.00 the property holds two pointers (28.00's still holds one): the actor, and its FortInventoryInterface part, which starts at 0x290.
	auto WorldInventory = &PlayerController->GetWorldInventory();
	WorldInventory[0] = Inventory;

	if (RvaOnBuild(30.00, 0x290)) // only where the 0x290 was looked up
		((uint64*)WorldInventory)[1] = __int64(Inventory) + 0x290;

	LOG_INFO(LogDev, "Inventory: made one for the player, the game had not.");
}

void AFortGameModeAthena::Athena_HandleStartingNewPlayerHook(AFortGameModeAthena* GameMode, AActor* NewPlayerActor)
{
	UFortAbilitySet* DeferredTacticalSprintSet = nullptr;

	if (NewPlayerActor == GetLocalPlayerController()) // we dont really need this but it also functions as a nullptr check usually
		return;

	auto GameState = GameMode->GetGameStateAthena();

	static auto CurrentPlaylistDataOffset = GameState->GetOffset("CurrentPlaylistData", false);
	auto CurrentPlaylist = CurrentPlaylistDataOffset == -1 && Fortnite_Version < 6 ? nullptr : GameState->GetCurrentPlaylist();

	LOG_INFO(LogPlayer, "HandleStartingNewPlayer!");

	MakeMissingInventory(Cast<AFortPlayerController>(NewPlayerActor));

	if (Globals::bAutoRestart)
	{
		static int LastNum123 = 15;

		if (GetWorld()->GetNetDriver()->GetClientConnections().Num() >= NumRequiredPlayersToStart && LastNum123 != Globals::AmountOfListens)
		{
			LastNum123 = Globals::AmountOfListens;

			float Duration = AutoBusStartSeconds;
			float EarlyDuration = Duration;

			float TimeSeconds = UGameplayStatics::GetTimeSeconds(GetWorld());

			Warmup::Set(GameMode, GameState, TimeSeconds, TimeSeconds + Duration, Duration, EarlyDuration);

			LOG_INFO(LogDev, "Auto starting bus in {}.", AutoBusStartSeconds);
		}
	}

	static auto XPComponentOffset = NewPlayerActor->GetOffset("XPComponent", false);

	if (XPComponentOffset != -1)
	{
		auto XPComponent = NewPlayerActor->Get(XPComponentOffset);

		if (XPComponent)
		{
			static auto bRegisteredWithQuestManagerOffset = XPComponent->GetOffset("bRegisteredWithQuestManager");
			if (bRegisteredWithQuestManagerOffset != -1)
			{
				XPComponent->Get<bool>(bRegisteredWithQuestManagerOffset) = true;

				static auto OnRep_bRegisteredWithQuestManagerFn = FindObject<UFunction>("/Script/FortniteGame.FortPlayerControllerAthenaXPComponent.OnRep_bRegisteredWithQuestManager");

				if (OnRep_bRegisteredWithQuestManagerFn)
					XPComponent->ProcessEvent(OnRep_bRegisteredWithQuestManagerFn);
			}
		}
	}

	SetUpMatchOnce(GameMode, GameState);

	auto NewPlayer = (AFortPlayerControllerAthena*)NewPlayerActor;

	auto PlayerStateAthena = NewPlayer->GetPlayerStateAthena();

	if (!PlayerStateAthena)
		return Athena_HandleStartingNewPlayerOriginal(GameMode, NewPlayerActor);

	static auto CharacterPartsOffset = PlayerStateAthena->GetOffset("CharacterParts", false);
	static auto CustomCharacterPartsStruct = FindObject<UStruct>(L"/Script/FortniteGame.CustomCharacterParts");
	auto CharacterParts = PlayerStateAthena->GetPtr<__int64>(CharacterPartsOffset);

	static auto PartsOffset = FindOffsetStruct("/Script/FortniteGame.CustomCharacterParts", "Parts", false);
	auto Parts = (UObject**)(__int64(CharacterParts) + PartsOffset); // UCustomCharacterPart* Parts[0x6]

	static auto CustomCharacterPartClass = FindObject<UClass>(L"/Script/FortniteGame.CustomCharacterPart");

	if (Globals::bNoMCP)
	{
		if (CharacterPartsOffset != -1) // && CustomCharacterPartsStruct)
		{
			static auto headPart = LoadObject("/Game/Characters/CharacterParts/Female/Medium/Heads/F_Med_Head1.F_Med_Head1", CustomCharacterPartClass);
			static auto bodyPart = LoadObject("/Game/Characters/CharacterParts/Female/Medium/Bodies/F_Med_Soldier_01.F_Med_Soldier_01", CustomCharacterPartClass);
			static auto backpackPart = LoadObject("/Game/Characters/CharacterParts/Backpacks/NoBackpack.NoBackpack", CustomCharacterPartClass);

			Parts[(int)EFortCustomPartType::Head] = headPart;
			Parts[(int)EFortCustomPartType::Body] = bodyPart;
			Parts[(int)EFortCustomPartType::Backpack] = backpackPart;

			static auto OnRep_CharacterPartsFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPlayerState.OnRep_CharacterParts");
			PlayerStateAthena->ProcessEvent(OnRep_CharacterPartsFn);
		}
	}

	if (auto MatchReportPtr = NewPlayer->GetMatchReport())
		*MatchReportPtr = (UAthenaPlayerMatchReport*)UGameplayStatics::SpawnObject(UAthenaPlayerMatchReport::StaticClass(), NewPlayer); // idk when to do this

	// On 26.x the team isn't picked yet when we get here (TeamIndex 0, SquadId wraps to 254 and the player isn't
	// counted as alive). Pick it ourselves, the same way bots get theirs.
	if (Engine_Version >= 500 && PlayerStateAthena->GetTeamIndex() < NumToSubtractFromSquadId + 1)
	{
		auto PickedTeam = AFortGameModeAthena::Athena_PickTeamHook(GameMode, 0, NewPlayer);
		LOG_INFO(LogDev, "Player had no team yet (TeamIndex {}), picked {}.", PlayerStateAthena->GetTeamIndex(), PickedTeam);
		PlayerStateAthena->GetTeamIndex() = PickedTeam;
	}

	static auto SquadIdOffset = PlayerStateAthena->GetOffset("SquadId", false);

	if (SquadIdOffset != -1)
		PlayerStateAthena->GetSquadId() = PlayerStateAthena->GetTeamIndex() - NumToSubtractFromSquadId; // wrong place to do this

	TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState{};
	WeakPlayerState.ObjectIndex = PlayerStateAthena->InternalIndex;
	WeakPlayerState.ObjectSerialNumber = GetItemByIndex(PlayerStateAthena->InternalIndex)->SerialNumber;

	if (auto TeamsArrayContainer = GameState->GetTeamsArrayContainer())
	{
		auto& SquadArray = TeamsArrayContainer->SquadsArray.at(PlayerStateAthena->GetSquadId());
		SquadArray.Add(WeakPlayerState);
	}

	GameState->AddPlayerStateToGameMemberInfo(PlayerStateAthena);

	LOG_INFO(LogDev, "New player going on TeamIndex {} with SquadId {}", PlayerStateAthena->GetTeamIndex(), SquadIdOffset != -1 ? PlayerStateAthena->GetSquadId() : -1);

	if (Engine_Version >= 500) // 26.x: the loading screen waits on these (previously only needed below 14, kept off there)
	{
		static auto bHasServerFinishedLoadingOffset = NewPlayer->GetOffset("bHasServerFinishedLoading", false);
		static auto OnRep_bHasServerFinishedLoadingFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPlayerController.OnRep_bHasServerFinishedLoading");

		// 26.30: use the game's own AFortPlayerController::SetHasFinishedLoading(bool) so the flag is marked for replication.
		static auto SetHasFinishedLoading = (void (*)(AActor*, bool))(RvaOnBuild(26.30, 0x230B544) | RvaOnBuild(23.30, 0x11AF02C) | KnownAddresses::Get("SetHasFinishedLoading")); // the others give 0

		if (SetHasFinishedLoading)
		{
			LOG_INFO(LogDev, "Calling SetHasFinishedLoading(true) for the new player.");
			SetHasFinishedLoading(NewPlayer, true);
		}
		else if (bHasServerFinishedLoadingOffset != -1)
		{
			NewPlayer->Get<bool>(bHasServerFinishedLoadingOffset) = true;

			if (OnRep_bHasServerFinishedLoadingFn)
				NewPlayer->ProcessEvent(OnRep_bHasServerFinishedLoadingFn);
		}

		static auto bHasStartedPlayingOffset = PlayerStateAthena->GetOffset("bHasStartedPlaying", false);
		static auto bHasStartedPlayingProp = PlayerStateAthena->GetProperty("bHasStartedPlaying", false);
		static auto OnRep_bHasStartedPlayingFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPlayerState.OnRep_bHasStartedPlaying");

		if (bHasStartedPlayingOffset != -1 && bHasStartedPlayingProp)
		{
			PlayerStateAthena->SetBitfieldValue(bHasStartedPlayingOffset, GetFieldMask(bHasStartedPlayingProp), true);

			if (OnRep_bHasStartedPlayingFn)
				PlayerStateAthena->ProcessEvent(OnRep_bHasStartedPlayingFn);
		}
	}

	PlayerStateAthena->GetWorldPlayerId() = PlayerStateAthena->GetPlayerID();

	auto PlayerAbilitySet = GetPlayerAbilitySet();
	auto AbilitySystemComponent = PlayerStateAthena->GetAbilitySystemComponent();

	if (PlayerAbilitySet && Fortnite_Version == 12.00)
	{
		// Reboot left the abilities out on 12.00 without saying why. Try them, and survive if they crash.
		auto Give = [&]() { PlayerAbilitySet->GiveToAbilitySystem(AbilitySystemComponent); };
		void* Address = nullptr;

		if (FishBots::RunGuarded([](void* Context) { (*(decltype(Give)*)Context)(); }, &Give, &Address))
			LOG_INFO(LogDev, "Gave the player their abilities.")
		else
			LOG_ERROR(LogDev, "Caught a crash at exe+0x{:x} while giving abilities.", __int64(Address) - __int64(GetModuleHandleW(0)));
	}
	else if (PlayerAbilitySet)
	{
		PlayerAbilitySet->GiveToAbilitySystem(AbilitySystemComponent);

		if (Fortnite_Version >= 21)
		{
#if 0
			static auto BGAClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			auto TacticalSprintClass = LoadObject<UClass>("/TacticalSprint/Gameplay/GA_Athena_GrantTacticalSprint.GA_Athena_GrantTacticalSprint_C", BGAClass);
			AbilitySystemComponent->GiveAbilityEasy(TacticalSprintClass);
#else
			// The plugin's mount point was renamed to /TacticalSprintGame/ in later seasons (26.30).
			static UFortAbilitySet* TacticalSprintAbilitySet = nullptr;
			static bool bTriedTacticalSprint = false;

			if (!bTriedTacticalSprint)
			{
				bTriedTacticalSprint = true;

				for (auto Path : { "/TacticalSprintGame/Gameplay/AS_TacticalSprint.AS_TacticalSprint", "/TacticalSprint/Gameplay/AS_TacticalSprint.AS_TacticalSprint" })
				{
					if ((TacticalSprintAbilitySet = LoadObject<UFortAbilitySet>(Path, UFortAbilitySet::StaticClass())))
					{
						LOG_INFO(LogDev, "Tactical sprint ability set: {}", Path);
						break;
					}
				}

				if (!TacticalSprintAbilitySet)
					LOG_WARN(LogDev, "Tactical sprint ability set not found (no stamina).");
			}

			// Granted after the warmup pawn exists (end of this function): granted before it, the server never
			// ran sprint in warmup.
			if (HasServerFixes())
				DeferredTacticalSprintSet = TacticalSprintAbilitySet;
#endif
		}
	}

	static auto PlayerCameraManagerOffset = NewPlayer->GetOffset("PlayerCameraManager");
	auto PlayerCameraManager = NewPlayer->Get(PlayerCameraManagerOffset);

	if (PlayerCameraManager)
	{
		static auto ViewRollMinOffset = PlayerCameraManager->GetOffset("ViewRollMin");
		PlayerCameraManager->Get<float>(ViewRollMinOffset) = 0;

		static auto ViewRollMaxOffset = PlayerCameraManager->GetOffset("ViewRollMax");
		PlayerCameraManager->Get<float>(ViewRollMaxOffset) = 0;
	}

	if (Globals::bCreative)
	{
		static auto CreativePortalManagerOffset = GameState->GetOffset("CreativePortalManager");
		auto CreativePortalManager = GameState->Get(CreativePortalManagerOffset);

		static auto AvailablePortalsOffset = CreativePortalManager->GetOffset("AvailablePortals", false);

		AFortAthenaCreativePortal* Portal = nullptr;

		if (AvailablePortalsOffset != -1)
		{
			auto& AvailablePortals = CreativePortalManager->Get<TArray<AActor*>>(AvailablePortalsOffset);

			if (AvailablePortals.Num() > 0)
			{
				Portal = (AFortAthenaCreativePortal*)AvailablePortals.at(0);
				AvailablePortals.Remove(0);

				static auto UsedPortalsOffset = CreativePortalManager->GetOffset("UsedPortals");
				auto& UsedPortals = CreativePortalManager->Get<TArray<AActor*>>(UsedPortalsOffset);
				UsedPortals.Add(Portal);
			}
			else
			{
				LOG_WARN(LogCreative, "AvaliablePortals size is 0!");
			}
		}
		else
		{
			static auto AllPortalsOffset = CreativePortalManager->GetOffset("AllPortals");
			auto& AllPortals = CreativePortalManager->Get<TArray<AFortAthenaCreativePortal*>>(AllPortalsOffset);
		
			for (int i = 0; i < AllPortals.size(); i++)
			{
				auto CurrentPortal = AllPortals.at(i);

				if (!CurrentPortal->GetLinkedVolume() || CurrentPortal->GetLinkedVolume()->GetVolumeState() == EVolumeState::Ready)
					continue;

				Portal = CurrentPortal;
				break;
			}
		}

		if (Portal)
		{
			// Portal->GetCreatorName() = PlayerStateAthena->GetPlayerName();

			auto OwningPlayer = Portal->GetOwningPlayer();

			static auto UniqueIdOffset = PlayerStateAthena->GetOffset("UniqueId");
			auto PlayerStateUniqueId = UniqueIdOffset != -1 ? PlayerStateAthena->GetPtr<FUniqueNetIdRepl>(UniqueIdOffset) : nullptr;

			if (OwningPlayer != nullptr && PlayerStateUniqueId)
			{
				CopyStruct(OwningPlayer, PlayerStateUniqueId, FUniqueNetIdRepl::GetSizeOfStruct());
				// *(FUniqueNetIdReplExperimental*)OwningPlayer = PlayerStateUniqueId;
			}

			Portal->GetPortalOpen() = true;

			static auto PlayersReadyOffset = Portal->GetOffset("PlayersReady", false);

			if (PlayersReadyOffset != -1)
			{
				auto& PlayersReady = Portal->Get<TArray<FUniqueNetIdRepl>>(PlayersReadyOffset);
				PlayersReady.AddPtr(PlayerStateUniqueId, FUniqueNetIdRepl::GetSizeOfStruct()); // im not even sure what this is for
			}

			static auto bUserInitiatedLoadOffset = Portal->GetOffset("bUserInitiatedLoad", false);

			if (bUserInitiatedLoadOffset != -1)
				Portal->GetUserInitiatedLoad() = true;

			Portal->GetInErrorState() = false;

			static auto OwnedPortalOffset = NewPlayer->GetOffset("OwnedPortal");
			NewPlayer->Get<AFortAthenaCreativePortal*>(OwnedPortalOffset) = Portal;

			NewPlayer->GetCreativePlotLinkedVolume() = Portal->GetLinkedVolume();

			// OnRep_CreativePlotLinkedVolume ?

			Portal->GetLinkedVolume()->GetVolumeState() = EVolumeState::Ready;

			static auto IslandPlayset = FindObject<UFortPlaysetItemDefinition>("/Game/Playsets/PID_Playset_60x60_Composed.PID_Playset_60x60_Composed");

			if (auto Volume = NewPlayer->GetCreativePlotLinkedVolume())
			{
				// if (IslandPlayset)
					// Volume->UpdateSize({ (float)IslandPlayset->Get<int>("SizeX"), (float)IslandPlayset->Get<int>("SizeY"), (float)IslandPlayset->Get<int>("SizeZ") });

				static auto FortLevelSaveComponentClass = FindObject<UClass>("/Script/FortniteGame.FortLevelSaveComponent");
				auto LevelSaveComponent = (UObject*)Volume->GetComponentByClass(FortLevelSaveComponentClass);

				if (LevelSaveComponent)
				{
					static auto AccountIdOfOwnerOffset = LevelSaveComponent->GetOffset("AccountIdOfOwner");
					LevelSaveComponent->GetPtr<FUniqueNetIdRepl>(AccountIdOfOwnerOffset)->CopyFromAnotherUniqueId(PlayerStateUniqueId);
					// CopyStruct(LevelSaveComponent->GetPtr<FUniqueNetIdReplExperimental>(AccountIdOfOwnerOffset), PlayerStateUniqueId, FUniqueNetIdRepl::GetSizeOfStruct());
					// LevelSaveComponent->Get<FUniqueNetIdReplExperimental>(AccountIdOfOwnerOffset) = PlayerStateUniqueId;

					static auto bIsLoadedOffset = LevelSaveComponent->GetOffset("bIsLoaded");
					LevelSaveComponent->Get<bool>(bIsLoadedOffset) = true;
				}
			}

			UFortPlaysetItemDefinition::ShowPlayset(IslandPlayset, Portal->GetLinkedVolume());

			LOG_INFO(LogCreative, "Initialized player portal!");
		}
		else
		{
			LOG_INFO(LogCreative, "Failed to find an open portal!");
		}
	}

	LOG_INFO(LogDev, "HandleStartingNewPlayer end");

	if (Engine_Version <= 420)
	{
		static auto OverriddenBackpackSizeOffset = NewPlayer->GetOffset("OverriddenBackpackSize");
		LOG_INFO(LogDev, "NewPlayer->Get<int>(OverriddenBackpackSizeOffset): {}", NewPlayer->Get<int>(OverriddenBackpackSizeOffset));
		NewPlayer->Get<int>(OverriddenBackpackSizeOffset) = 5;
	}

	Athena_HandleStartingNewPlayerOriginal(GameMode, NewPlayerActor);

	// 26.x doesn't spawn the warmup pawn on its own any more; without one the client's loading screen never drops.
	if (Engine_Version >= 500 && !NewPlayer->GetPawn())
	{
		LOG_INFO(LogDev, "Player has no pawn after HandleStartingNewPlayer, restarting them.");
		GameMode->RestartPlayer(NewPlayer);

		if (!NewPlayer->GetPawn())
			LOG_WARN(LogDev, "RestartPlayer didn't give the player a pawn.");
	}

	if (DeferredTacticalSprintSet)
	{
		if (auto PS = Cast<AFortPlayerStateAthena>(NewPlayer->GetPlayerState()))
		{
			DeferredTacticalSprintSet->GiveToAbilitySystem(PS->GetAbilitySystemComponent());
			LOG_INFO(LogDev, "Granted tactical sprint after the warmup pawn spawned (pawn {}).", __int64(NewPlayer->GetPawn()));
		}
	}
}

void AFortGameModeAthena::SetZoneToIndexHook(AFortGameModeAthena* GameModeAthena, int OverridePhaseMaybeIDFK)
{
	LOG_INFO(LogDev, "OverridePhaseMaybeIDFK: {}", OverridePhaseMaybeIDFK);
	return SetZoneToIndexOriginal(GameModeAthena, OverridePhaseMaybeIDFK);
}
