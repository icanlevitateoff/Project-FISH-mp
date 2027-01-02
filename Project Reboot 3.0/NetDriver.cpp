#include <unordered_map>
#include <format>
#include "NetDriver.h"

#include "reboot.h"
#include "Actor.h"
#include "NetConnection.h"
#include "FortPlayerControllerAthena.h"
#include "GameplayStatics.h"
#include "KismetMathLibrary.h"
#include "botmatch.h"
#include <random>
#include "Package.h"
#include "AssertionMacros.h"
#include "bots.h"
#include "fishbots.h"
#include "gamebots11.h"
#include "guards12.h"
#include "afterride26.h"
#include "staleability.h"
#include "fortnitemares26.h"
#include "drops12.h"
#include "aircraft26.h"
#include "perf26.h"
#include "lootwatch11.h"
#include "FortPickup.h"
#include "vehicles26.h"
#include "oldbuilds.h"
#include "boatshot12.h"
#include "destroyed26.h"
#include "sendlist26.h"
#include "augments26.h"
#include "animals26.h"
#include "slowheal28.h"
#include "medallion28.h"
#include "bossicons28.h"
#include "ascender26.h"
#include "zipexit26.h"
#include "npcloot26.h"
#include "conversation26.h"
#include "guards26.h"
#include "npcs26.h"
#include "botskins26.h"
#include "verse26.h"
#include "carbody26.h"
#include "gaspump26.h"
#include "nozzle26.h"
#include "hidingprop26.h"
#include "carcrash26.h"
#include "sink26.h"
#include "golden26.h"
#include "tiers26.h"
#include "bounty26.h"
#include "vault26.h"
#include "matchstate.h"
#include "characters26.h"
#include "drops26.h"
#include "mapactors26.h"
#include "rails26.h"
#include "ram26.h"
#include "structures26.h"
#include "playspace26.h"
#include "knownaddresses.h"
#include "pickup26.h"
#include <cmath>
#include <algorithm>
#include "gui.h"

enum class EChannelCloseReason : uint8
{
	Destroyed,
	Dormancy,
	LevelUnloaded,
	Relevancy,
	TearOff,
	/* reserved */
	MAX = 15		// this value is used for serialization, modifying it may require a network version change
};

FNetworkObjectList& UNetDriver::GetNetworkObjectList()
{
	return *(*(TSharedPtr<FNetworkObjectList>*)(__int64(this) + Offsets::NetworkObjectList));
}

bool ShouldUseNetworkObjectList()
{
	return Fortnite_Version < 20;
}

void UNetDriver::RemoveNetworkActor(AActor* Actor)
{
	GetNetworkObjectList().Remove(Actor);

	// RenamedStartupActors.Remove(Actor->GetFName());
}

// 11.50: chests gave their loot on the server, but it never showed up in FISH's game, nor did bots after they had landed (28 December).
// The game sends each player no more than its "net speed" allows, meant for the internet of 2019. Thousands of pickups
// and 95 bots likely use that up, so new things wait. Raise it, and log what it was.
static void WatchLoot(UNetDriver* NetDriver);
static void WatchNearBots(UNetDriver* NetDriver);
static void WatchNearLoot(UNetDriver* NetDriver);

static void RaiseNetSpeed(UNetDriver* NetDriver)
{
	constexpr int Speed = 2000000; // bytes per second at most, not what is really used
	static ULONGLONG Next = 0;
	static int Logged = 0;
	auto Time = GetTickCount64();

	if (!HasOldLootFixes() || Time < Next)
		return;

	Next = Time + 1000;
	static int MaxOffset = NetDriver->GetOffset("MaxClientRate", false), MaxInternetOffset = NetDriver->GetOffset("MaxInternetClientRate", false);
	auto& Connections = NetDriver->GetClientConnections();

	for (int i = 0; i < Connections.Num(); ++i)
	{
		auto Connection = Connections.at(i);
		static int SpeedOffset = Connection ? Connection->GetOffset("CurrentNetSpeed", false) : -1;

		if (!Connection || SpeedOffset == -1 || Connection->Get<int>(SpeedOffset) >= Speed)
			continue;

		if (Logged++ < 10)
		{
			LOG_INFO(LogNet, "Net speed: a player had {}, at most {} (internet {}); now {}.", Connection->Get<int>(SpeedOffset), MaxOffset != -1 ? NetDriver->Get<int>(MaxOffset) : -1,
				MaxInternetOffset != -1 ? NetDriver->Get<int>(MaxInternetOffset) : -1, Speed);
		}

		Connection->Get<int>(SpeedOffset) = Speed;
	}

	for (int Offset : { MaxOffset, MaxInternetOffset })
	{
		if (Offset != -1)
			NetDriver->Get<int>(Offset) = Speed;
	}
}

void UNetDriver::TickFlushHook(UNetDriver* NetDriver)
{
	RaiseNetSpeed(NetDriver);
	WatchLoot(NetDriver);
	WatchNearBots(NetDriver);
	WatchNearLoot(NetDriver);

	if (bShouldDestroyAllPlayerBuilds) // i hate this
	{
		auto AllBuildingSMActors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingSMActor::StaticClass());

		for (int i = 0; i < AllBuildingSMActors.Num(); i++)
		{
			auto CurrentBuildingSMActor = (ABuildingSMActor*)AllBuildingSMActors.at(i);

			if (CurrentBuildingSMActor->IsDestroyed() || CurrentBuildingSMActor->IsActorBeingDestroyed() || !CurrentBuildingSMActor->IsPlayerPlaced()) continue;

			CurrentBuildingSMActor->SilentDie();
			// CurrentBuildingSMActor->K2_DestroyActor();
		}

		AllBuildingSMActors.Free();
		bShouldDestroyAllPlayerBuilds = false;
	}
	
	/* if (bEnableBotTick)
	{
		Bots::Tick();
	} */

	Perf26::Frame(NetDriver->GetClientConnections().Num(), (int)FishBots::AllBots.size());

	{
		Perf26::FScope Scope(Perf26::Phases);
		AFortGameModeAthena::TickGamePhase26(); Aircraft26::Tick(); Pickup26::TickOldBuilds(); Vehicles26::Tick(); CarBody26::Tick(); CarBody26::FindGround = Animals26::FindGround; CarBody26::TickRiders(NetDriver); AfterRide26::Tick(NetDriver); StaleAbility::Tick(FishBots::RunGuarded); CarCrash26::Tick(NetDriver); Sink26::Tick(NetDriver); GasPump26::Tick(); Nozzle26::Tick(); HidingProp26::Tick(); AbilityTrace26::OnAbilityEvent = [](UObject* Ability, UFunction* Function) { Ram26::Watch(Ability, Function); Rails26::WatchBlade(Ability); SlowHeal28::Watch(Ability, Function); }; SlowHeal28::Tick(); Medallion28::Tick(); BossIcons28::Tick(); Ram26::Tick(); Golden26::Tick(); Tiers26::Tick(); Bounty26::Tick(); Vault26::Tick(); Ascender26::Tick(NetDriver); ZipExit26::Tick(NetDriver); Verse26::Tick(); Animals26::Tick(); Characters26::Tick(); NpcLoot26::Tick(); Guards26::Tick(); Conversation26::Tick(); Playspace26::Look(true); Npcs26::Tick(); BotSkins26::Tick(); MapActors26::Tick(); Drops26::Tick(); Augments26::Tick(); Rails26::Tick(NetDriver); Structures26::Tick(); OldBuilds::Tick(); BoatShot12::Tick(NetDriver); MatchState::Tick(NetDriver);
		Fortnitemares26::Tick();
	}

	{
		Perf26::FScope Scope(Perf26::Bots);
		FishBots::Tick();
		GameBots11::Tick();
		Guards12::Tick();
		Drops12::Tick();
		BotMatch::Tick();
	}

	if (FishBots::ConsumeStartMatchRequest() && !bStartedBus)
	{
		auto GameMode = (AFortGameModeAthena*)GetWorld()->GetGameMode();
		auto GameState = Cast<AFortGameStateAthena>(GameMode->GetGameState());

		bStartedBus = true;
		AmountOfPlayersWhenBusStart = GameState->GetPlayersLeft();
		GameMode->StartAircraftPhase();

		LOG_INFO(LogBots, "FishBots: lobby filled, starting the bus.");
	}

	if (Globals::bStartedListening)
	{
		Perf26::FScope Scope(Perf26::Replication);

		if (!Globals::bShouldUseReplicationGraph)
		{
			NetDriver->ServerReplicateActors();
		}
		else
		{
			static auto ReplicationDriverOffset = NetDriver->GetOffset("ReplicationDriver"/*, false */);

			if (auto ReplicationDriver = NetDriver->Get(ReplicationDriverOffset))
			{
				reinterpret_cast<void(*)(UObject*)>(ReplicationDriver->VFTable[Offsets::ServerReplicateActors])(ReplicationDriver);
			}
			else
			{
				// LOG_INFO(LogDev, "ReplicationDriver is nul!!?1//33/221/4/124/123"); // 3.3 MOMENT
			}
		}
	}

	Perf26::FScope Scope(Perf26::Flush);
	return TickFlushOriginal(NetDriver);
}

enum class EChannelCreateFlags : uint32_t
{
	None = (1 << 0),
	OpenedLocally = (1 << 1)
};

int32 ServerReplicateActors_PrepConnections(UNetDriver* NetDriver)
{
	auto& ClientConnections = NetDriver->GetClientConnections();

	int32 NumClientsToTick = ClientConnections.Num();

	bool bFoundReadyConnection = false;

	for (int32 ConnIdx = 0; ConnIdx < ClientConnections.Num(); ConnIdx++)
	{
		UNetConnection* Connection = ClientConnections.at(ConnIdx);
		if (!Connection) continue;
		// check(Connection->State == USOCK_Pending || Connection->State == USOCK_Open || Connection->State == USOCK_Closed);
		// checkSlow(Connection->GetUChildConnection() == NULL);

		AActor* OwningActor = Connection->GetOwningActor();

		if (OwningActor != NULL) // && /* Connection->State == USOCK_Open && */ (Connection->Driver->Time - Connection->LastReceiveTime < 1.5f))
		{
			bFoundReadyConnection = true;

			AActor* DesiredViewTarget = OwningActor;

			if (Connection->GetPlayerController())
			{
				if (AActor* ViewTarget = Connection->GetPlayerController()->GetViewTarget())
				{
					DesiredViewTarget = ViewTarget;
				}
			}

			Connection->GetViewTarget() = DesiredViewTarget;
		}
		else
		{
			Connection->GetViewTarget() = NULL;
		}
	}

	return bFoundReadyConnection ? NumClientsToTick : 0;
}

enum class ENetRole : uint8_t
{
	ROLE_None = 0,
	ROLE_SimulatedProxy = 1,
	ROLE_AutonomousProxy = 2,
	ROLE_Authority = 3,
	ROLE_MAX = 4
};

FORCEINLINE float FRand()
{
	std::random_device rd;
	std::mt19937 gen(rd());
	std::uniform_real_distribution<> dis(0, 1);
	float random_number = dis(gen);

	return random_number;
}

static FORCEINLINE bool ShouldActorGoDormant(AActor* Actor, const std::vector<FNetViewer>& ConnectionViewers, UActorChannel* Channel, const float Time, const bool bLowNetBandwidth)
{
	using enum ENetDormancy;

	static auto bPendingDormancyOffset = 0x30;
	static auto bPendingDormancyFieldMask = 0x0;
	static auto DormantOffset = 0x30;
	static auto DormantFieldMask = 0x0;

	if (Actor->GetNetDormancy() <= DORM_Awake || !Channel
		// || ReadBitfield((PlaceholderBitfield*)(__int64(Channel) + bPendingDormancyOffset), bPendingDormancyFieldMask) 
		// || ReadBitfield((PlaceholderBitfield*)(__int64(Channel) + DormantOffset), DormantFieldMask)
		|| Channel->IsPendingDormancy()
		|| Channel->IsDormant()
		)
	{
		// Either shouldn't go dormant, or is already dormant
		return false;
	}

	if (Actor->GetNetDormancy() == DORM_DormantPartial)
	{
		for (int32 viewerIdx = 0; viewerIdx < ConnectionViewers.size(); viewerIdx++)
		{
			// if (!Actor->GetNetDormancy(ConnectionViewers[viewerIdx].ViewLocation, ConnectionViewers[viewerIdx].ViewDir, ConnectionViewers[viewerIdx].InViewer, ConnectionViewers[viewerIdx].ViewTarget, Channel, Time, bLowNetBandwidth))
			if (!false) // ^ this just returns false soo (atleast AActor implementation)
			{
				return false;
			}
		}
	}

	return true;
}

static bool IsActorRelevantToConnection(AActor* Actor, std::vector<FNetViewer>&ConnectionViewers)
{
	for (int32 viewerIdx = 0; viewerIdx < ConnectionViewers.size(); ++viewerIdx)
	{
		if (!ConnectionViewers[viewerIdx].ViewTarget)
			continue;

		// if (Actor->IsNetRelevantFor(ConnectionViewers[viewerIdx].InViewer, ConnectionViewers[viewerIdx].ViewTarget, ConnectionViewers[viewerIdx].ViewLocation))
		// if (IsNetRelevantFor(Actor, ConnectionViewers[viewerIdx].InViewer, ConnectionViewers[viewerIdx].ViewTarget, ConnectionViewers[viewerIdx].ViewLocation))
		if (reinterpret_cast<bool(*)(AActor*, AActor*, AActor*, const FVector&)>(Actor->VFTable[Offsets::IsNetRelevantFor])(
			Actor, ConnectionViewers[viewerIdx].InViewer, ConnectionViewers[viewerIdx].ViewTarget, ConnectionViewers[viewerIdx].ViewLocation))
		{
			return true;
		}
	}

	return false;
}

static FNetViewer ConstructNetViewer(UNetConnection* NetConnection)
{
	FNetViewer newViewer{};
	newViewer.Connection = NetConnection;
	newViewer.InViewer = NetConnection->GetPlayerController() ? NetConnection->GetPlayerController() : NetConnection->GetOwningActor();
	newViewer.ViewTarget = NetConnection->GetViewTarget();

	if (!NetConnection->GetOwningActor() || !(!NetConnection->GetPlayerController() || (NetConnection->GetPlayerController() == NetConnection->GetOwningActor())))
		return newViewer;

	APlayerController* ViewingController = NetConnection->GetPlayerController();

	newViewer.ViewLocation = newViewer.ViewTarget->GetActorLocation();

	if (ViewingController)
	{
		static auto ControlRotationOffset = ViewingController->GetOffset("ControlRotation");
		FRotator ViewRotation = ViewingController->Get<FRotator>(ControlRotationOffset); // hmmmm // ViewingController->GetControlRotation();
		// AFortPlayerControllerAthena::GetPlayerViewPointHook(Cast<AFortPlayerControllerAthena>(ViewingController, false), newViewer.ViewLocation, ViewRotation);
		ViewingController->GetActorEyesViewPoint(&newViewer.ViewLocation, &ViewRotation); // HMMM

		// static auto GetActorEyesViewPointOffset = 0x5B0;
		// void (*GetActorEyesViewPointOriginal)(AController*, FVector * a2, FRotator * a3) = decltype(GetActorEyesViewPointOriginal)(ViewingController->VFTable[GetActorEyesViewPointOffset / 8]);
		// GetActorEyesViewPointOriginal(ViewingController, &newViewer.ViewLocation, &ViewRotation);
		// AFortPlayerControllerAthena::GetPlayerViewPointHook((AFortPlayerControllerAthena*)ViewingController, newViewer.ViewLocation, ViewRotation);
		newViewer.ViewDir = ViewRotation.Vector();
	}

	return newViewer;
}

// Where a connection looks from. The connection must have a view target.
static std::vector<FNetViewer> GetViewers(UNetConnection* Connection)
{
	std::vector<FNetViewer> ConnectionViewers;
	ConnectionViewers.push_back(ConstructNetViewer(Connection));

	// Somebody who watches another player: their controller can still give an old place as its viewpoint, and then
	// everything around the watched player counts as out of range. Look from the watched player too.
	if (HasServerFixes() && ConnectionViewers[0].ViewTarget)
	{
		auto Watched = ConnectionViewers[0];
		Watched.ViewLocation = Watched.ViewTarget->GetActorLocation();
		auto Viewpoint = ConnectionViewers[0].ViewLocation;
		double Apart = std::sqrt(std::pow(Watched.ViewLocation.X - Viewpoint.X, 2) + std::pow(Watched.ViewLocation.Y - Viewpoint.Y, 2) + std::pow(Watched.ViewLocation.Z - Viewpoint.Z, 2));

		if (Apart > 1000.0)
		{
			ConnectionViewers.push_back(Watched);
			static ULONGLONG NextLog = 0;

			if (GetTickCount64() >= NextLog)
			{
				NextLog = GetTickCount64() + 30000;
				LOG_INFO(LogDev, "Sending: the view target {} is {:.0f} m from the controller's viewpoint, looking from both.", Watched.ViewTarget->GetName(), Apart / 100.0);
			}
		}
	}

	return ConnectionViewers;
}

void UNetDriver::ServerReplicateActors_BuildConsiderList(std::vector<FNetworkObjectInfo*>& OutConsiderList, float ServerTickTime)
{
	std::vector<AActor*> ActorsToRemove;

	if (ShouldUseNetworkObjectList())
	{
		auto& ActiveObjects = GetNetworkObjectList().ActiveNetworkObjects;

		auto World = GetWorld();

		for (const TSharedPtr<FNetworkObjectInfo>& ActorInfo : ActiveObjects)
		{
			if (!ActorInfo->bPendingNetUpdate && UGameplayStatics::GetTimeSeconds(GetWorld()) <= ActorInfo->NextUpdateTime)
			{
				continue;
			}

			auto Actor = ActorInfo->Actor;

			if (!Actor)
				continue;

			if (Actor->IsPendingKillPending())
				// if (Actor->IsPendingKill())
			{
				ActorsToRemove.push_back(Actor);
				continue;
			}

			static auto RemoteRoleOffset = Actor->GetOffset("RemoteRole");

			if (Actor->Get<ENetRole>(RemoteRoleOffset) == ENetRole::ROLE_None)
			{
				ActorsToRemove.push_back(Actor);
				continue;
			}

			// We should add a NetDriverName check but I don't believe it is needed.

			// We should check if the actor is initialized here.

			// We should check the level stuff here.

			static auto NetDormancyOffset = Actor->GetOffset("NetDormancy");

			if (Actor->Get<ENetDormancy>(NetDormancyOffset) == ENetDormancy::DORM_Initial && Actor->IsNetStartupActor()) // IsDormInitialStartupActor 
			{
				continue;
			}

			// We should check NeedsLoadForClient here.
			// We should make sure the actor is in the same world here but I don't believe it is needed.

			if (ActorInfo->LastNetReplicateTime == 0)
			{
				ActorInfo->LastNetReplicateTime = UGameplayStatics::GetTimeSeconds(World);
				ActorInfo->OptimalNetUpdateDelta = 1.0f / Actor->GetNetUpdateFrequency();
			}

			const float ScaleDownStartTime = 2.0f;
			const float ScaleDownTimeRange = 5.0f;

			const float LastReplicateDelta = UGameplayStatics::GetTimeSeconds(World) - ActorInfo->LastNetReplicateTime;

			if (LastReplicateDelta > ScaleDownStartTime)
			{
				static auto MinNetUpdateFrequencyOffset = Actor->GetOffset("MinNetUpdateFrequency");

				if (Actor->Get<float>(MinNetUpdateFrequencyOffset) == 0.0f)
				{
					Actor->Get<float>(MinNetUpdateFrequencyOffset) = 2.0f;
				}

				const float MinOptimalDelta = 1.0f / Actor->GetNetUpdateFrequency();									  // Don't go faster than NetUpdateFrequency
				const float MaxOptimalDelta = max(1.0f / Actor->GetMinNetUpdateFrequency(), MinOptimalDelta); // Don't go slower than MinNetUpdateFrequency (or NetUpdateFrequency if it's slower)

				const float Alpha = std::clamp((LastReplicateDelta - ScaleDownStartTime) / ScaleDownTimeRange, 0.0f, 1.0f); // should we use fmath?
				ActorInfo->OptimalNetUpdateDelta = std::lerp(MinOptimalDelta, MaxOptimalDelta, Alpha); // should we use fmath?
			}

			if (!ActorInfo->bPendingNetUpdate)
			{
				constexpr bool bUseAdapativeNetFrequency = false;
				const float NextUpdateDelta = bUseAdapativeNetFrequency ? ActorInfo->OptimalNetUpdateDelta : 1.0f / Actor->GetNetUpdateFrequency();

				// then set the next update time
				float ServerTickTime = 1.f / 30;
				ActorInfo->NextUpdateTime = UGameplayStatics::GetTimeSeconds(World) + FRand() * ServerTickTime + NextUpdateDelta;
				static auto TimeOffset = GetOffset("Time");
				ActorInfo->LastNetUpdateTime = Get<float>(TimeOffset);
			}

			ActorInfo->bPendingNetUpdate = false;

			OutConsiderList.push_back(ActorInfo.Get());

			static void (*CallPreReplication)(AActor*, UNetDriver*) = decltype(CallPreReplication)(Addresses::CallPreReplication);
			CallPreReplication(Actor, this);
		}
	}
	else
	{
		static int Frame = 0;
		++Frame;

		// The server has the map around every bot loaded, and nobody can be sent actors from pieces of map they don't have on
		// screen. Leave those out first: they were most of the list.
		std::vector<Destroyed26::FShownCheck> ShownChecks;

		if (HasServerFixes())
		{
			for (int i = 0; i < GetClientConnections().Num(); ++i)
			{
				if (auto Connection = GetClientConnections().at(i))
					ShownChecks.emplace_back(Connection);
			}
		}

		std::vector<AActor*> Turns;

		if (SendList26::Collect(this, ShownChecks, Turns))
		{
			std::vector<FNetViewer> Viewers;

			for (int i = 0; i < GetClientConnections().Num(); ++i)
			{
				auto Connection = GetClientConnections().at(i);

				if (!Connection || !Connection->GetViewTarget())
					continue;

				auto ConnectionViewers = GetViewers(Connection);
				Viewers.insert(Viewers.end(), ConnectionViewers.begin(), ConnectionViewers.end());
			}

			static auto RemoteRoleOffset = AActor::StaticClass()->CreateDefaultObject()->GetOffset("RemoteRole");
			static auto NetDormancyOffset = AActor::StaticClass()->CreateDefaultObject()->GetOffset("NetDormancy");
			static void (*CallPreReplication)(AActor*, UNetDriver*) = decltype(CallPreReplication)(Addresses::CallPreReplication);

			for (auto Actor : Turns)
			{
				if (Actor->IsPendingKillPending() || Actor->Get<ENetRole>(RemoteRoleOffset) == ENetRole::ROLE_None)
					continue;

				bool bPlaced = Actor->IsNetStartupActor();

				if (bPlaced && Actor->Get<ENetDormancy>(NetDormancyOffset) == ENetDormancy::DORM_Initial)
					continue;

				// Out of everybody's range: a placed actor keeps its channel and gets nothing, so leave it out. Others stay on
				// the list, because their channel may have to close, but they have nothing to prepare.
				bool bInRange = !Offsets::IsNetRelevantFor || Actor->IsAlwaysRelevant() || Actor->UsesOwnerRelevancy() || Actor->IsOnlyRelevantToOwner()
					|| IsActorRelevantToConnection(Actor, Viewers);

				if (!bInRange && bPlaced)
					continue;

				auto ActorInfo = new FNetworkObjectInfo;
				ActorInfo->Actor = Actor;
				OutConsiderList.push_back(ActorInfo);

				if (bInRange)
					CallPreReplication(Actor, this);
			}

			AActor::ForcedUpdates.clear();
			return;
		}

		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AActor::StaticClass());

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Actor = Actors.at(i);

			if (!Actor->DoesReplicate())
				continue;

			if (!ShownChecks.empty() && std::none_of(ShownChecks.begin(), ShownChecks.end(), [&](auto& Check) { return Check.CanSend(Actor); }))
				continue;

			// Actors that ask for few updates (buildings, trees, chests) get their turn every few frames, spread evenly, or at
			// once after a ForceNetUpdate of ours. Never less often than every 5th frame, so doors and damage stay prompt.
			if (HasServerFixes())
			{
				float Frequency = Actor->GetNetUpdateFrequency();
				int Every = Frequency <= 6.f ? 5 : Frequency < 30.f ? (int)(30.f / Frequency) : 1;

				if (Every > 1 && (Frame + Actor->InternalIndex) % Every != 0 && !AActor::ForcedUpdates.contains(Actor))
					continue;
			}

			if (Actor->IsPendingKillPending())
				// if (Actor->IsPendingKill())
			{
				// ActorsToRemove.push_back(Actor);
				continue;
			}

			static auto RemoteRoleOffset = Actor->GetOffset("RemoteRole");

			if (Actor->Get<ENetRole>(RemoteRoleOffset) == ENetRole::ROLE_None)
			{
				// ActorsToRemove.push_back(Actor);
				continue;
			}

			// We should add a NetDriverName check but I don't believe it is needed.
			if (Actor->GetNetDriverName() != this->GetNetDriverName())
			{
				// ActorsToRemove.push_back(Actor);
				continue;
			}

			// We should check if the actor is initialized here.

			// We should check the level stuff here.

			static auto NetDormancyOffset = Actor->GetOffset("NetDormancy");

			if (Actor->Get<ENetDormancy>(NetDormancyOffset) == ENetDormancy::DORM_Initial && Actor->IsNetStartupActor()) // IsDormInitialStartupActor
			{
				continue;
			}

			// World partition HLOD proxies are built on each side and never replicate; with the whole map loaded on
			// the server they started going out and failing on the client.
			if (HasServerFixes())
			{
				static std::unordered_map<UObject*, bool> IsHLODClass;
				auto Class = (UObject*)Actor->ClassPrivate;
				auto Found = IsHLODClass.find(Class);

				if (Found == IsHLODClass.end())
					Found = IsHLODClass.emplace(Class, Class && Class->GetName().find("HLOD") != std::string::npos).first;

				if (Found->second)
					continue;
			}

			auto ActorInfo = new FNetworkObjectInfo;
			ActorInfo->Actor = Actor;

			OutConsiderList.push_back(ActorInfo);

			static void (*CallPreReplication)(AActor*, UNetDriver*) = decltype(CallPreReplication)(Addresses::CallPreReplication);
			CallPreReplication(Actor, this);
		}

		Actors.Free();
		AActor::ForcedUpdates.clear();
	}

	for (auto Actor : ActorsToRemove)
	{
		if (!Actor)
			continue;

		/* LOG_INFO(LogDev, "Removing actor: {}", Actor ? Actor->GetFullName() : "InvalidObject");
		RemoveNetworkActor(Actor);
		LOG_INFO(LogDev, "Finished removing actor."); */
	}
}

// The connection's actor channels by actor. Searching the channel list again for every actor took most of the frame.
static void GetActorChannels(UNetConnection* Connection, std::unordered_map<AActor*, UActorChannel*>& Out)
{
	static auto OpenChannelsOffset = Connection->GetOffset("OpenChannels");
	auto& OpenChannels = Connection->Get<TArray<UChannel*>>(OpenChannelsOffset);

	static auto ActorChannelClass = FindObject<UClass>(L"/Script/Engine.ActorChannel");

	Out.reserve(OpenChannels.Num());

	for (int i = 0; i < OpenChannels.Num(); ++i)
	{
		auto Channel = OpenChannels.at(i);

		if (!Channel)
			continue;

		// LOG_INFO(LogReplication, "[{}] Class {}", i, Channel->ClassPrivate ? Channel->ClassPrivate->GetFullName() : "InvalidObject");

		if (!Channel->IsA(ActorChannelClass)) // (Channel->ClassPrivate == ActorChannelClass)
			continue;

		static auto ActorOffset = Channel->GetOffset("Actor");
		auto ChannelActor = Channel->Get<AActor*>(ActorOffset);

		if (ChannelActor)
			Out.emplace(ChannelActor, (UActorChannel*)Channel); // keeps the first one
	}
}

static void WatchLoot(UNetDriver* NetDriver)
{
	static const ULONGLONG Looks[] = { 300, 2000, 6000, 15000 }; // milliseconds after the chest was opened
	auto Time = GetTickCount64();
	auto& Connections = NetDriver->GetClientConnections();

	for (size_t i = 0; i < LootWatch11::Items.size();)
	{
		auto& Item = LootWatch11::Items[i];

		if (Time < Item.Since + Looks[Item.Looks])
		{
			++i;
			continue;
		}

		float Seconds = (Time - Item.Since) / 1000.f;

		if (!FishBots::IsLive(Item.Pickup, Item.Index) || Item.Pickup->IsActorBeingDestroyed())
		{
			LOG_INFO(LogNet, "Chest loot: after {:.1f}s a pickup is gone.", Seconds);
			LootWatch11::Items.erase(LootWatch11::Items.begin() + i);
			continue;
		}

		auto Pickup = (AFortPickup*)Item.Pickup;
		auto At = Pickup->GetActorLocation();
		static int RoleOffset = Pickup->GetOffset("Role", false), RemoteRoleOffset = Pickup->GetOffset("RemoteRole", false), DormancyOffset = Pickup->GetOffset("NetDormancy", false);
		std::string Sent;

		for (int k = 0; k < Connections.Num(); ++k)
		{
			auto Connection = Connections.at(k);

			if (!Connection)
				continue;

			std::unordered_map<AActor*, UActorChannel*> Channels;
			GetActorChannels(Connection, Channels);
			auto PC = Connection->GetPlayerController();
			auto Pawn = PC ? PC->GetPawn() : nullptr;
			auto PawnAt = Pawn ? Pawn->GetActorLocation() : FVector();
			Sent += std::format(" [player at {:.0f} {:.0f} {:.0f}: {}, {} channels]", (double)PawnAt.X, (double)PawnAt.Y, (double)PawnAt.Z, Channels.contains(Item.Pickup) ? "sent" : "NOT sent", Channels.size());
		}

		LOG_INFO(LogNet, "Chest loot: after {:.1f}s {} is at {:.0f} {:.0f} {:.0f}, toss state {}, role {}/{}, dormancy {}, replicates {}:{}", Seconds, Pickup->GetName(), (double)At.X, (double)At.Y, (double)At.Z,
			(int)Pickup->GetPickupLocationData()->GetTossState(), RoleOffset != -1 ? (int)Pickup->Get<uint8>(RoleOffset) : -1, RemoteRoleOffset != -1 ? (int)Pickup->Get<uint8>(RemoteRoleOffset) : -1,
			DormancyOffset != -1 ? (int)Pickup->Get<uint8>(DormancyOffset) : -1, Pickup->DoesReplicate(), Sent);

		if (++Item.Looks >= 4)
			LootWatch11::Items.erase(LootWatch11::Items.begin() + i);
		else
			++i;
	}
}

// 13.40: thousands of pickups lie on the floor and FISH saw none (28 December). Logs the ones around each player and which were sent.
static void WatchNearLoot(UNetDriver* NetDriver)
{
	static ULONGLONG Next = 0;
	static FLogBudget Budget{ 60 };
	auto Time = GetTickCount64();

	if (!HasOldLootFixes() || Time < Next)
		return;

	Next = Time + 10000;
	auto& Connections = NetDriver->GetClientConnections();

	if (Connections.Num() == 0)
		return;

	static auto PickupClass = FindObject<UClass>(L"/Script/FortniteGame.FortPickupAthena");

	if (!PickupClass)
		return;

	TArray<AActor*> Pickups{};

	for (int k = 0; k < Connections.Num(); ++k)
	{
		auto Connection = Connections.at(k);
		auto PC = Connection ? Connection->GetPlayerController() : nullptr;
		auto Mine = PC ? PC->GetPawn() : nullptr;

		if (!Mine || !Budget.Take())
			continue;

		if (Pickups.Num() == 0)
			Pickups = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PickupClass);

		std::unordered_map<AActor*, UActorChannel*> Channels;
		GetActorChannels(Connection, Channels);
		auto Place = Mine->GetActorLocation();
		AActor* Closest = nullptr;
		double Best = 0;
		int Near = 0, Sent = 0, Below = 0;

		for (int i = 0; i < Pickups.Num(); ++i)
		{
			auto Pickup = Pickups.at(i);

			if (!Pickup || Pickup->IsActorBeingDestroyed())
				continue;

			auto At = Pickup->GetActorLocation();
			double Distance = FishBots::Dist2D(Place, At);
			Below += At.Z < -10000;

			if (Distance < 10000)
			{
				++Near;
				Sent += Channels.contains(Pickup);
			}

			if (!Closest || Distance < Best)
			{
				Closest = Pickup;
				Best = Distance;
			}
		}

		if (!Closest)
		{
			LOG_INFO(LogNet, "Near loot: there are no pickups at all.");
			continue;
		}

		static int RoleOffset = Closest->GetOffset("Role", false), RemoteRoleOffset = Closest->GetOffset("RemoteRole", false);
		LOG_INFO(LogNet, "Near loot: {} pickups, {} far below the map; {} within 100 m of the player, {} of them sent. Closest: {:.0f} m away, {:.0f} m above the player, role {}/{}, dormancy {}, {}.",
			Pickups.Num(), Below, Near, Sent, Best / 100.0, (double)(Closest->GetActorLocation().Z - Place.Z) / 100.0, RoleOffset != -1 ? (int)Closest->Get<uint8>(RoleOffset) : -1,
			RemoteRoleOffset != -1 ? (int)Closest->Get<uint8>(RemoteRoleOffset) : -1, (int)Closest->GetNetDormancy(), Channels.contains(Closest) ? "sent" : "NOT sent");
	}

	Pickups.Free();
}

// 11.50: the bots closest to each player, and whether the player was sent them. Players don't see bots after the bus (28 December).
static void WatchNearBots(UNetDriver* NetDriver)
{
	static ULONGLONG Next = 0;
	auto Time = GetTickCount64();

	if (!UsesGameBots() || Time < Next)
		return;

	Next = Time + 10000;
	auto& Connections = NetDriver->GetClientConnections();

	if (Connections.Num() == 0)
		return;

	auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());

	for (int k = 0; k < Connections.Num(); ++k)
	{
		auto Connection = Connections.at(k);
		auto PC = Connection ? Connection->GetPlayerController() : nullptr;
		auto Mine = PC ? PC->GetPawn() : nullptr;

		if (!Mine)
			continue;

		std::unordered_map<AActor*, UActorChannel*> Channels;
		GetActorChannels(Connection, Channels);
		auto Place = Mine->GetActorLocation();
		std::vector<std::pair<double, AActor*>> Near;
		int Sent = 0;

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);
			auto Pawn = Controller && !Controller->IsActorBeingDestroyed() ? (AActor*)Controller->GetPawn() : nullptr;

			if (!Pawn || Pawn->IsActorBeingDestroyed())
				continue;

			Near.push_back({ FishBots::Dist2D(Place, Pawn->GetActorLocation()), Pawn });
			Sent += Channels.contains(Pawn);
		}

		std::sort(Near.begin(), Near.end());
		std::string Text;

		for (size_t i = 0; i < Near.size() && i < 3; ++i)
		{
			auto Pawn = Near[i].second;
			static int HiddenOffset = Pawn->GetOffset("bHidden", false);
			static auto HiddenMask = HiddenOffset != -1 ? GetFieldMask(Pawn->GetProperty("bHidden", false)) : (uint8_t)0;
			Text += std::format(" [{:.0f} m, height {:.0f}, {}{}]", Near[i].first / 100.0, (double)Pawn->GetActorLocation().Z, Channels.contains(Pawn) ? "sent" : "NOT sent",
				HiddenOffset != -1 && Pawn->ReadBitfieldValue(HiddenOffset, HiddenMask) ? ", hidden" : "");
		}

		LOG_INFO(LogNet, "Near bots: player at {:.0f} {:.0f} {:.0f}, {} of {} bots sent, {} channels; closest:{}", (double)Place.X, (double)Place.Y, (double)Place.Z, Sent, Near.size(), Channels.size(), Text);
	}

	Controllers.Free();
}

// An actor the server let go of, such as a pawn that just died. Its channel has to close with the reason TearOff: only that
// makes the client run TornOff, which starts the death. Without it a dead pawn stands there until the server deletes it.
// True once there is nothing left to send for it.
static bool FinishTearOff(AActor* Actor, UActorChannel* Channel, bool bJustSent)
{
	static std::unordered_map<UActorChannel*, std::pair<int, int>> Closed; // the actor (index, serial number) each channel closed for

	if (!Channel)
		return true; // never sent to this player, so it stays that way

	std::pair<int, int> Id = { Actor->InternalIndex, GetItemByIndex(Actor->InternalIndex)->SerialNumber };
	auto Found = Closed.find(Channel);

	if (Found != Closed.end() && Found->second == Id)
		return true; // waiting for the client to confirm

	if (!bJustSent)
		return false;

	Closed[Channel] = Id;
	reinterpret_cast<void(*)(UActorChannel*, EChannelCloseReason)>(Addresses::ActorChannelClose)(Channel, EChannelCloseReason::TearOff);

	static int Logged = 0;

	if (Logged++ < 150)
		LOG_INFO(LogDev, "TearOff: told a player that {} is on its own now.", Actor->GetName());

	return true;
}

static FORCEINLINE bool IsActorDormant(FNetworkObjectInfo* ActorInfo, const TWeakObjectPtr<UNetConnection>& Connection)
{
	// If actor is already dormant on this channel, then skip replication entirely
	return ActorInfo->DormantConnections.Contains(Connection);
}

bool UNetDriver::IsLevelInitializedForActor(const AActor* InActor, const UNetConnection* InConnection) const
{
	if (Fortnite_Version >= 2.42) // idk
	{
		return true;
	}

/* #if !(UE_BUILD_SHIPPING || UE_BUILD_TEST) // (Milxnor) This is on some ue versions and others not.
	if (!InActor || !InConnection)
		return false;

	// check(World == InActor->GetWorld());
#endif */

	bool bFirstWorldCheck = Engine_Version == 416 
		? (InConnection->GetClientWorldPackageName() == GetWorld()->GetOutermost()->GetFName())
		: (InConnection->GetClientWorldPackageName() == GetWorldPackage()->NamePrivate);

	const bool bCorrectWorld = (bFirstWorldCheck && InConnection->ClientHasInitializedLevelFor(InActor));
	const bool bIsConnectionPC = (InActor == InConnection->GetPlayerController());
	// LOG_INFO(LogDev, "Finished call {}", bCorrectWorld || bIsConnectionPC);
	return bCorrectWorld || bIsConnectionPC;
}

TMap<FNetworkGUID, FActorDestructionInfo>* GetDestroyedStartupOrDormantActors(UNetDriver* Driver)
{
	static int off = Fortnite_Version == 1.11 ? 0x228 : 0; // 0x240

	return off == 0 ? nullptr : (TMap<FNetworkGUID, FActorDestructionInfo>*)(__int64(Driver) + off);
}

TSet<FNetworkGUID>* GetDestroyedStartupOrDormantActors(UNetConnection* NetConnection)
{
	static int off = Fortnite_Version == 1.11 ? 0x33678 : 0;

	return off == 0 ? nullptr : (TSet<FNetworkGUID>*)(__int64(NetConnection) + off);
}

using FArchive = void;

bool IsError(FArchive* Ar)
{
	return false;
}

void SerializeChecksum(FArchive* Ar, uint32 x, bool ErrorOK)
{
	/*
	if (Ar->IsLoading())
	{
		uint32 Magic = 0;
		Ar << Magic;
		if ((!ErrorOK || !IsError(Ar)) 
			// && !ensure(Magic == x)
			)
		{
			// UE_LOG(LogCoreNet, Warning, TEXT("%d == %d"), Magic, x);
		}

	}
	else
	{
		uint32 Magic = x;
		Ar << Magic;
	}
	*/
}

#define NET_CHECKSUM(Ser) \
{ \
	SerializeChecksum(Ser,0xE282FA84, false); \
}

struct FPacketIdRange
{
	FPacketIdRange(int32 _First, int32 _Last) : First(_First), Last(_Last) { }
	FPacketIdRange(int32 PacketId) : First(PacketId), Last(PacketId) { }
	FPacketIdRange() : First(INDEX_NONE), Last(INDEX_NONE) { }
	int32 First;
	int32 Last;

	bool InRange(int32 PacketId) const
	{
		return (First <= PacketId && PacketId <= Last);
	}
};

void SetChannelActorForDestroy(UActorChannel* Channel, FActorDestructionInfo* DestructInfo)
{
	auto Connection = Channel->GetConnection();

	if (
		true
		// && !Channel->IsClosing()
			// && (Connection->State == USOCK_Open || Connection->State == USOCK_Pending)
		)
	{

		// Send a close notify, and wait for ack.
		struct FOutBunch
		{
			char pad[0x600]; // idk real size
		};

		FOutBunch CloseBunch{};
		FOutBunch(*ConstructorFOutBunch)(FOutBunch*, UChannel* , bool) = decltype(ConstructorFOutBunch)(__int64(GetModuleHandleW(0)) + 0x194E800);
		ConstructorFOutBunch(&CloseBunch, Channel, 1);
		// check(!CloseBunch.IsError());
		// check(CloseBunch.bClose);

		// https://imgur.com/a/EtKFkrD

		*(bool*)(__int64(&CloseBunch) + 0xE8) = 1;
		*(bool*)(__int64(&CloseBunch) + 0xE6) = 0;

		// Serialize DestructInfo
		// NET_CHECKSUM(CloseBunch); // This is to mirror the Checksum in UPackageMapClient::SerializeNewActor

		using UPackageMap = UObject;

		reinterpret_cast<bool(*)(UPackageMap*, FArchive* Ar, UObject* InOuter, FNetworkGUID NetGUID, FString ObjName)>(Connection->GetPackageMap()->VFTable[0x238 / 8])(Connection->GetPackageMap(), &CloseBunch, DestructInfo->ObjOuter.Get(), DestructInfo->NetGUID, DestructInfo->PathName);

		// UE_LOG(LogNetTraffic, Log, TEXT("SetChannelActorForDestroy: Channel %d. NetGUID <%s> Path: %s. Bits: %d"), ChIndex, *DestructInfo->NetGUID.ToString(), *DestructInfo->PathName, CloseBunch.GetNumBits());
		// UE_LOG(LogNetDormancy, Verbose, TEXT("SetChannelActorForDestroy: Channel %d. NetGUID <%s> Path: %s. Bits: %d"), ChIndex, *DestructInfo->NetGUID.ToString(), *DestructInfo->PathName, CloseBunch.GetNumBits());

		// 0x196E9C0
		reinterpret_cast<FPacketIdRange(*)(UActorChannel*, FOutBunch*, bool)>(Channel->VFTable[0x288 / 8])(Channel, &CloseBunch, false);
	}
}

enum ESetChannelActorFlags
{
	None = 0,
	SkipReplicatorCreation = (1 << 0),
	SkipMarkActive = (1 << 1),
};

TSet<FName>* GetClientVisibleLevelNames(UNetConnection* NetConnection)
{
	return (TSet<FName>*)(__int64(NetConnection) + 0x336C8);
}

int32 UNetDriver::ServerReplicateActors()
{
	int32 Updated = 0;

	++(*(int*)(__int64(this) + Offsets::ReplicationFrame));

	const int32 NumClientsToTick = ServerReplicateActors_PrepConnections(this);
	// LOG_INFO(LogDev, "NumClientsToTick: {}", NumClientsToTick);
	if (NumClientsToTick == 0)
	{
		// No connections are ready this frame
		return 0;
	}

	// AFortWorldSettings* WorldSettings = GetFortWorldSettings(NetDriver->World);

	// bool bCPUSaturated = false;
	float ServerTickTime = GetMaxTickRateHook();
	/* if (ServerTickTime == 0.f)
	{
		ServerTickTime = DeltaSeconds;
	}
	else */
	{
		ServerTickTime = 1.f / ServerTickTime;
		// bCPUSaturated = DeltaSeconds > 1.2f * ServerTickTime;
	}

	bool bUseNetworkObjectList = ShouldUseNetworkObjectList();

	std::vector<FNetworkObjectInfo*> ConsiderList;

	if (bUseNetworkObjectList)
		ConsiderList.reserve(GetNetworkObjectList().ActiveNetworkObjects.Num());

	auto World = GetWorld();

	{
		Perf26::FScope Scope(Perf26::Listing);
		ServerReplicateActors_BuildConsiderList(ConsiderList, ServerTickTime);
		Perf26::Listed += (int)ConsiderList.size();
	}

	// LOG_INFO(LogReplication, "Considering {} actors.", ConsiderList.size());

	static UChannel* (*CreateChannel)(UNetConnection*, int, bool, int32_t) = decltype(CreateChannel)(Addresses::CreateChannel);
	static __int64 (*ReplicateActor)(UActorChannel*) = decltype(ReplicateActor)(Addresses::ReplicateActor);
	static UObject* (*CreateChannelByName)(UNetConnection* Connection, const FName& ChName, EChannelCreateFlags CreateFlags, int32_t ChannelIndex) = decltype(CreateChannelByName)(Addresses::CreateChannel);
	static __int64 (*SetChannelActor)(UActorChannel*, AActor*) = decltype(SetChannelActor)(Addresses::SetChannelActor);
	static __int64 (*SetChannelActor2)(UActorChannel*, AActor*, ESetChannelActorFlags) = decltype(SetChannelActor2)(Addresses::SetChannelActor);
	static FName ActorName = UKismetStringLibrary::Conv_StringToName(L"Actor");

	for (int32 i = 0; i < this->GetClientConnections().Num(); ++i)
	{
		UNetConnection* Connection = this->GetClientConnections().at(i);

		if (!Connection)
			continue;

		if (i >= NumClientsToTick)
			continue;

		if (!Connection->GetViewTarget())
			continue;

		if (Addresses::SendClientAdjustment)
		{
			if (Connection->GetPlayerController())
			{
				static void (*SendClientAdjustment)(APlayerController*) = decltype(SendClientAdjustment)(Addresses::SendClientAdjustment);
				SendClientAdjustment(Connection->GetPlayerController());
			}
		}

		// 26.30: the client waits for bHasServerFinishedLoading before it builds its quickbars and drops the loading
		// screen. We set it at join, but the client never received it. Keep it set, and while the client hasn't
		// reported finished loading, flip it off and on (through the game's own setter, which marks it for
		// replication) every few seconds so it gets re-sent.
		uint8 DbgServerLoaded = 255, DbgClientLoaded = 255;

		if (Engine_Version >= 500)
		{
			if (auto PC = Connection->GetPlayerController())
			{
				static auto SetHasFinishedLoading = (void (*)(AActor*, bool))(RvaOnBuild(26.30, 0x230B544) | RvaOnBuild(23.30, 0x11AF02C) | KnownAddresses::Get("SetHasFinishedLoading")); // the others give 0
				static int ServerLoadedOffset = PC->GetOffset("bHasServerFinishedLoading", false);
				static int ClientLoadedOffset = PC->GetOffset("bHasClientFinishedLoading", false);

				if (ServerLoadedOffset != -1)
					DbgServerLoaded = PC->Get<uint8>(ServerLoadedOffset);

				if (ClientLoadedOffset != -1)
					DbgClientLoaded = PC->Get<uint8>(ClientLoadedOffset);

				struct FLoadingNudge { double NextNudge = 0; bool bTurnBackOn = false; };
				static std::unordered_map<AActor*, FLoadingNudge> Nudges;
				auto& Nudge = Nudges[PC];
				double NowSeconds = UGameplayStatics::GetTimeSeconds(World);

				if (SetHasFinishedLoading && ServerLoadedOffset != -1 && ((APlayerController*)PC)->GetPawn())
				{
					if (Nudge.bTurnBackOn)
					{
						Nudge.bTurnBackOn = false;
						SetHasFinishedLoading(PC, true);
					}
					else if (DbgServerLoaded == 0)
					{
						LOG_INFO(LogDev, "bHasServerFinishedLoading was reset to 0, setting it again.");
						SetHasFinishedLoading(PC, true);
					}
					// (The old off/on toggle is gone: the real cause was the 26.30 ReplicationFrame offset.)
				}
			}
		}

		// Make weak ptr once for IsActorDormant call
		TWeakObjectPtr<UNetConnection> WeakConnection{};
		WeakConnection.ObjectIndex = Connection->InternalIndex;
		WeakConnection.ObjectSerialNumber = GetItemByIndex(Connection->InternalIndex)->SerialNumber;

		/* GetNetTag()++;
		Connection->GetTickCount()++;

		for (int32 j = 0; j < Connection->GetSentTemporaries().Num(); j++) 	// Set up to skip all sent temporary actors
		{
			Connection->GetSentTemporaries().at(j)->GetNetTag() = GetNetTag();
		} */

		std::vector<FActorDestructionInfo*> DeletionEntries;

#if 0
		auto ConnectionDestroyedStartupOrDormantActors = GetDestroyedStartupOrDormantActors(Connection);

		if (ConnectionDestroyedStartupOrDormantActors)
		{
			auto DriverDestroyedStartupOrDormantActors = GetDestroyedStartupOrDormantActors(this);

			if (DriverDestroyedStartupOrDormantActors)
			{
				for (FNetworkGUID& ConnectionIt : *ConnectionDestroyedStartupOrDormantActors)
				{
					FActorDestructionInfo* DInfo = nullptr;

					for (TPair<FNetworkGUID, FActorDestructionInfo>& DriverIt : *DriverDestroyedStartupOrDormantActors)
					{
						if (DriverIt.First == ConnectionIt)
						{
							DInfo = &DriverIt.Second;
							break;
						}
					}

					if (!DInfo) continue; // should never happen

					DeletionEntries.push_back(DInfo);
				}
			}
		}

		LOG_INFO(LogDev, "DeletionEntries: {}", DeletionEntries.size());
#endif

		for (FActorDestructionInfo* DeletionEntry : DeletionEntries)
		{
			LOG_INFO(LogDev, "PathName: {}", DeletionEntry->PathName.Data.Data ? DeletionEntry->PathName.ToString() : "Null");

			if (DeletionEntry->StreamingLevelName != -1)
			{
				auto ClientVisibleLevelNames = GetClientVisibleLevelNames(Connection);

				bool bFound = false;

				for (FName& ClientVisibleLevelName : *ClientVisibleLevelNames)
				{
					if (ClientVisibleLevelName == DeletionEntry->StreamingLevelName)
					{
						bFound = true;
						break;
					}
				}

				if (!bFound)
					continue;
			}

			UActorChannel* Channel = nullptr;

			if (Engine_Version >= 422)
			{
				int ChannelIndex = -1; // 4294967295
				Channel = (UActorChannel*)CreateChannelByName(Connection, ActorName, EChannelCreateFlags::OpenedLocally, ChannelIndex);
			}
			else
			{
				Channel = (UActorChannel*)CreateChannel(Connection, 2, true, -1);
			}

			if (Channel)
			{
				// FinalRelevantCount++;

				SetChannelActorForDestroy(Channel, DeletionEntry);						   // Send a close bunch on the new channel
				GetDestroyedStartupOrDormantActors(Connection)->Remove(DeletionEntry->NetGUID); // Remove from connections to-be-destroyed list (close bunch of reliable, so it will make it there)
			}
		}

		// Replication stats, logged every 5 seconds per connection (debugging 26.x clients that stop receiving updates).
		int StatConsidered = 0, StatHadChannel = 0, StatClosedIrrelevant = 0, StatReplicated = 0, StatReplicateFalse = 0;
		bool bPCHasChannel = false;
		__int64 PCReplicateResult = -1;

		std::unordered_map<AActor*, UActorChannel*> ActorChannels;
		GetActorChannels(Connection, ActorChannels);

		auto ConnectionViewers = GetViewers(Connection);

		if (HasServerFixes())
			Destroyed26::Send(this, Connection, ConnectionViewers.back().ViewLocation);

		Destroyed26::FShownCheck ShownCheck(Connection);

		for (auto& ActorInfo : ConsiderList)
		{
			if (!ActorInfo || !ActorInfo->Actor)
				continue;

			auto Actor = ActorInfo->Actor;

			auto FoundChannel = ActorChannels.find(Actor);
			auto Channel = FoundChannel != ActorChannels.end() ? FoundChannel->second : nullptr;
			StatConsidered++;

			if (Channel)
				StatHadChannel++;

			/* if (IsActorDormant(ActorInfo, WeakConnection))
			{
				continue;
			} */

			const bool bTornOff = HasServerFixes() && Addresses::ActorChannelClose && Actor->IsTearOff();

			if (bTornOff && FinishTearOff(Actor, Channel, false))
				continue;

			const bool bLevelInitializedForActor = IsLevelInitializedForActor(Actor, Connection) && (Channel || ShownCheck.CanSend(Actor));

			if (!Channel)
			{
				if (!bLevelInitializedForActor)
				{
					continue;
				}

				/* if (!IsActorRelevantToConnection(Actor, ConnectionViewers))
				{
					// If not relevant (and we don't have a channel), skip
					continue;
				} */
			}

			bool bLowNetBandwidth = false;

			// See of actor wants to try and go dormant
			/* if (ShouldActorGoDormant(Actor, ConnectionViewers, Channel, GetTime(), bLowNetBandwidth))
			{
				// LOG_INFO(LogDev, "Actor is going dormant!");

				// Channel is marked to go dormant now once all properties have been replicated (but is not dormant yet)
				Channel->StartBecomingDormant();
			} */

			if (Addresses::ActorChannelClose && Offsets::IsNetRelevantFor)
			{
				static void (*ActorChannelClose)(UActorChannel*) = decltype(ActorChannelClose)(Addresses::ActorChannelClose);
				static void (*ActorChannelCloseParams)(UActorChannel*, EChannelCloseReason) = decltype(ActorChannelCloseParams)(Addresses::ActorChannelClose);

				if (!Actor->IsAlwaysRelevant())
				{
					if (!Actor->UsesOwnerRelevancy() && !Actor->IsOnlyRelevantToOwner())
					{
						if (Connection->GetViewTarget())
						{
							if (!IsActorRelevantToConnection(Actor, ConnectionViewers))
							{
								// LOG_INFO(LogReplication, "Actor is not relevant!");

								// 26.x: a placed (startup) actor whose channel closes is destroyed on the client and can't be
								// sent again ("SerializeNewActor failed", the missing gas station wall). Leave its channel open
								// and just skip updates while it's out of range.
								if (Channel && Fortnite_Version > 20 && Actor->IsNetStartupActor())
									continue;

								if (Channel)
								{
									StatClosedIrrelevant++;
									// can we just call yes
									if (Fortnite_Version > 20)
										ActorChannelCloseParams(Channel, EChannelCloseReason::Relevancy);
									else
										ActorChannelClose(Channel);
								}

								continue;
							}
						}
					}
					else
					{
						// TODO ?
					}
				}
			}

			if (!Channel)
			{
				if (// !Offsets::IsNetRelevantFor && 
					Actor->IsA(APlayerController::StaticClass()) && Actor != Connection->GetPlayerController()) // isnetrelevantfor should handle this iirc
					continue;

				if (bLevelInitializedForActor)
				{
					if (Engine_Version >= 422)
					{
						int ChannelIndex = -1; // 4294967295
						Channel = (UActorChannel*)CreateChannelByName(Connection, ActorName, EChannelCreateFlags::OpenedLocally, ChannelIndex);
					}
					else
					{
						Channel = (UActorChannel*)CreateChannel(Connection, 2, true, -1);
					}

					if (Channel)
					{
						if (Engine_Version >= 424)
							SetChannelActor2(Channel, Actor, ESetChannelActorFlags::None);
						else
							SetChannelActor(Channel, Actor);
					}
				}

				else if (Actor->GetNetUpdateFrequency() < 1.0f)
				{
					ActorInfo->NextUpdateTime = UGameplayStatics::GetTimeSeconds(GetWorld()) + 0.2f * FRand();
				}
			}

			if (Channel)
			{
				// LOG_INFO(LogDev, "Actor: {}", Actor->GetFullName());
				auto ReplicateResult = ReplicateActor(Channel);

				if (bTornOff)
					FinishTearOff(Actor, Channel, true);

				if (Actor == Connection->GetPlayerController())
				{
					bPCHasChannel = true;
					PCReplicateResult = ReplicateResult;
				}

				if (ReplicateResult)
					StatReplicated++;
				else
					StatReplicateFalse++;

				if (ReplicateResult)
				{
					if (bUseNetworkObjectList)
					{
						// LOG_INFO(LogReplication, "Replicated Actor!");
						auto TimeSeconds = UGameplayStatics::GetTimeSeconds(World);
						const float MinOptimalDelta = 1.0f / Actor->GetNetUpdateFrequency();
						const float MaxOptimalDelta = max(1.0f / Actor->GetMinNetUpdateFrequency(), MinOptimalDelta);
						const float DeltaBetweenReplications = (TimeSeconds - ActorInfo->LastNetReplicateTime);

						// Choose an optimal time, we choose 70% of the actual rate to allow frequency to go up if needed
						ActorInfo->OptimalNetUpdateDelta = std::clamp(DeltaBetweenReplications * 0.7f, MinOptimalDelta, MaxOptimalDelta); // should we use fmath?
						ActorInfo->LastNetReplicateTime = TimeSeconds;
					}
				}
			}
		}

		if (Engine_Version >= 500)
		{
			static std::unordered_map<UNetConnection*, double> LastStatLog;
			double NowSeconds = UGameplayStatics::GetTimeSeconds(World);

			if (NowSeconds - LastStatLog[Connection] >= 5.0)
			{
				LastStatLog[Connection] = NowSeconds;
				LOG_INFO(LogReplication, "[ReplStats] conn {}: {} actors wait for the player to show their piece of map ({} shown).", i, ShownCheck.Waiting, ShownCheck.Shown.size());
				LOG_INFO(LogReplication, "[ReplStats] conn {} t={:.1f}: considered {}, had channel {}, closed (irrelevant) {}, ReplicateActor true {} / false {}, PC channel {} (last result {}), server loaded {}, client loaded {}, phase {}",
					i, NowSeconds, StatConsidered, StatHadChannel, StatClosedIrrelevant, StatReplicated, StatReplicateFalse, bPCHasChannel, PCReplicateResult, DbgServerLoaded, DbgClientLoaded, [&]() { auto GS = Cast<AFortGameStateAthena>(World->GetGameState()); return GS ? (int)GS->GetGamePhase() : -1; }());
			}
		}
	}

	if (!bUseNetworkObjectList) // BOOM
	{
		for (auto info : ConsiderList)
		{
			delete info;
		}	
	}

	// shuffle the list of connections if not all connections were ticked
	/*
	if (NumClientsToTick < NetDriver->ClientConnections.Num())
	{
		int32 NumConnectionsToMove = NumClientsToTick;
		while (NumConnectionsToMove > 0)
		{
			// move all the ticked connections to the end of the list so that the other connections are considered first for the next frame
			UNetConnection* Connection = NetDriver->ClientConnections[0];
			NetDriver->ClientConnections.RemoveAt(0, 1);
			NetDriver->ClientConnections.Add(Connection);
			NumConnectionsToMove--;
		}
	}
	*/

	return Updated;
}