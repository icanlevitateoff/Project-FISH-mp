#pragma once

// FishBots: open bot support for the Battle Royale game server.
//
// Bots are real pawns possessed by an AI controller. The AI controller matters: on a dedicated server only a locally
// controlled pawn runs its own movement, and a player controller with no client connection never is. Each bot has a
// small state machine (warmup, bus, skydive, loot, roam, fight, dead) driven from the server tick, and everything it
// touches goes through reflection (names, not hard-coded offsets), so one DLL can serve many builds.
//
// Target builds: Chapter 2 Season 1 (11.00) to Chapter 4 Season OG (27.11). The last build of each season is the
// primary target; every other build in the range runs as experimental. Below 11.00 the old PlayerBot code is used.

#include "finder.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "FortPlayerStateAthena.h"
#include "FortPlayerPawnAthena.h"
#include "FortPlayerControllerAthena.h"
#include "FortAthenaAIBotController.h"
#include "FortInventory.h"
#include "FortWeaponItemDefinition.h"
#include "FortPickup.h"
#include "BuildingContainer.h"
#include "FortSafeZoneIndicator.h"
#include "GameplayStatics.h"
#include "KismetStringLibrary.h"
#include "badspots.h"
#include "botnames.h"
#include "bots.h"
#include "testmode.h"
#include "warmup.h"
#include "fishbots_skill.h"

#include <cmath>
#include <algorithm>
#include <vector>
#include <string>
#include <random>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>

namespace AI26 { inline void RegisterInvoker(AActor* Pawn); } // ai26.h

namespace FishBots
{
	// Settings, shown in the server GUI and changed by the "fishbots" cheat command.
	inline bool bEnabled = true;
	inline bool bGameRunsBots = false; // The game spawns and drives its own bots on this build (gamebots11.h); FishBots stays idle.
	inline bool bFillLobby = true;          // Fill the match with bots once the first player is in warmup.
	constexpr int UsualBots = 95, RoomForPlayers = 5, MostBots = 500; // 500 only keeps typing mistakes out.

	// -botcap=250 on the server's command line.
	inline int ReadBotCap()
	{
		std::string Line = GetCommandLineA();
		auto At = Line.find("-botcap=");
		return At == std::string::npos ? UsualBots : (std::clamp)(std::atoi(Line.c_str() + At + 8), 0, MostBots);
	}

	inline int MaxBots = ReadBotCap();      // Usually leaves room for 5 players.
	inline int TargetPlayerCount = (std::max)(UsualBots, MaxBots) + RoomForPlayers; // Humans + bots the match is filled up to.

	// A cap above the usual one is meant to be filled, so the match grows with it. A lower one leaves the size alone.
	inline void SetBotCap(int Cap)
	{
		MaxBots = (std::clamp)(Cap, 0, MostBots);

		if (MaxBots > UsualBots)
			TargetPlayerCount = (std::max)(TargetPlayerCount, MaxBots + RoomForPlayers);
	}

	inline void SetTargetPlayers(int Count)
	{
		TargetPlayerCount = (std::clamp)(Count, 1, MostBots + RoomForPlayers);

		if (TargetPlayerCount > UsualBots + RoomForPlayers)
			MaxBots = (std::max)(MaxBots, TargetPlayerCount - RoomForPlayers);
	}

	// Bot intelligence (Official / Smart / Custom) and the per-bot skill numbers are in fishbots_skill.h.
	inline float Accuracy = 0.55f;          // Custom intelligence only: 0 = sprays everywhere, 1 = perfect aim.
	inline float ReactionTime = 0.45f;      // Custom intelligence only: seconds between spotting someone and shooting.
	inline float SightRange = 6000.f;       // Unreal units (1 m = 100 uu).
	inline float FillDelayMin = 50.f;       // Seconds after the first player joins before bots start filling.
	inline float FillDelayMax = 60.f;
	inline float LobbyRest = 3.f;           // Seconds between the last bot and the bus.
	inline float FillDuration = 30.f;       // Bots trickle in over this many seconds.
	inline float GetFillTime() { return FillDuration * (std::max)(1.f, (std::min)(TargetPlayerCount - RoomForPlayers, MaxBots) / (float)UsualBots); } // More bots, more time.
	inline bool bStartMatchAfterFill = true; // Start the bus as soon as the fill is done.
	inline bool bAllowExperimentalBuilds = true;
	inline bool bDebugLog = false;

	enum class EBotState : uint8
	{
		Warmup,
		InBus,
		Skydiving,
		Looting,
		Roaming,
		Fighting,
		Dead
	};

	inline const char* StateName(EBotState State)
	{
		switch (State)
		{
		case EBotState::Warmup: return "Warmup";
		case EBotState::InBus: return "InBus";
		case EBotState::Skydiving: return "Skydiving";
		case EBotState::Looting: return "Looting";
		case EBotState::Roaming: return "Roaming";
		case EBotState::Fighting: return "Fighting";
		case EBotState::Dead: return "Dead";
		}
		return "?";
	}

	// The last build of every season from Chapter 2 Season 1 to Chapter 4 Season OG.
	inline const double PrimaryBuilds[] = {
		11.50, 12.61, 13.40, 14.60, 15.50, 16.50, 17.50, 18.40, // Chapter 2
		19.40, 20.40, 21.51, 22.40,                             // Chapter 3
		23.50, 24.40, 25.30, 26.30, 27.11                       // Chapter 4 (27.11 is Season OG)
	};

	inline bool IsPrimaryBuild()
	{
		for (double Build : PrimaryBuilds)
		{
			if (std::abs(Fortnite_Version - Build) < 0.001)
				return true;
		}
		return false;
	}

	inline bool IsInSupportedRange() { return Fortnite_Version >= 11.00 && Fortnite_Version < 28.00 || Is2800() || Is3000(); }

	inline bool IsAvailable()
	{
		if (!IsInSupportedRange())
			return false;

		return IsPrimaryBuild() || bAllowExperimentalBuilds;
	}

	inline std::string SupportLabel()
	{
		if (!IsInSupportedRange())
			return "unsupported (FishBots covers 11.00 to 27.11, 28.00 and 30.00)";

		return IsPrimaryBuild() ? "primary build" : "experimental build";
	}

	// Calls a UFunction by its reflected parameter names, so the parameter layout always matches the running build
	// (float vectors before Chapter 3, double vectors after, extra parameters added over the seasons...).
	class FnCall
	{
	public:
		UFunction* Fn = nullptr;
		std::string FnPath;
		std::vector<uint8> Params;

		FnCall(const std::string& InFnPath) : FnPath(InFnPath)
		{
			Fn = FindObject<UFunction>(InFnPath);

			if (Fn)
				Params.resize(((UStruct*)Fn)->GetPropertiesSize() + 16, 0);
		}

		bool IsValid() const { return Fn != nullptr; }

		// Offsets are looked up once per parameter name, then cached.
		mutable std::vector<std::pair<std::string, int>> OffsetCache;

		int Offset(const std::string& ParamName) const
		{
			if (!Fn)
				return -1;

			for (auto& Cached : OffsetCache)
			{
				if (Cached.first == ParamName)
					return Cached.second;
			}

			int Found = FindOffsetStruct(FnPath, ParamName, false);
			OffsetCache.push_back({ ParamName, Found });
			return Found;
		}

		// Zeroes the parameters before a new call.
		FnCall& Reset()
		{
			std::fill(Params.begin(), Params.end(), 0);
			return *this;
		}

		template <typename T>
		FnCall& Set(const std::string& ParamName, const T& Value)
		{
			int Off = Offset(ParamName);

			if (Off != -1 && Off + sizeof(T) <= Params.size())
				*(T*)(Params.data() + Off) = Value;

			return *this;
		}

		template <typename T>
		T Get(const std::string& ParamName, T Default = T()) const
		{
			int Off = Offset(ParamName);

			if (Off == -1 || Off + sizeof(T) > Params.size())
				return Default;

			return *(T*)(Params.data() + Off);
		}

		bool Call(UObject* Object)
		{
			if (!Fn || !Object)
				return false;

			Object->ProcessEvent(Fn, Params.data());
			return true;
		}
	};

	inline float RandomRange(float Min, float Max)
	{
		static std::mt19937 Rng{ std::random_device{}() };
		std::uniform_real_distribution<float> Dist(Min, Max);
		return Dist(Rng);
	}

	inline double Dist2D(const FVector& A, const FVector& B)
	{
		double DX = A.X - B.X, DY = A.Y - B.Y;
		return std::sqrt(DX * DX + DY * DY);
	}

	inline double Dist3D(const FVector& A, const FVector& B)
	{
		double DX = A.X - B.X, DY = A.Y - B.Y, DZ = A.Z - B.Z;
		return std::sqrt(DX * DX + DY * DY + DZ * DZ);
	}

	inline FRotator LookAt(const FVector& From, const FVector& To)
	{
		double DX = To.X - From.X, DY = To.Y - From.Y, DZ = To.Z - From.Z;
		FRotator Rot{};
		Rot.Yaw = (decltype(Rot.Yaw))(std::atan2(DY, DX) * 180.0 / 3.14159265358979);
		Rot.Pitch = (decltype(Rot.Pitch))(std::atan2(DZ, std::sqrt(DX * DX + DY * DY)) * 180.0 / 3.14159265358979);
		Rot.Roll = 0;
		return Rot;
	}

	inline float Now() { return UGameplayStatics::GetTimeSeconds(GetWorld()); }

	// Small reflection wrappers around engine functions the codebase has no wrapper for yet.
	namespace Native
	{
		inline void AddMovementInput(APawn* Pawn, const FVector& Direction, float Scale = 1.f)
		{
			static FnCall Call("/Script/Engine.Pawn.AddMovementInput");
			Call.Reset().Set("WorldDirection", Direction).Set("ScaleValue", Scale).Set("bForce", true).Call(Pawn);
		}

		inline void SetControlRotation(AController* Controller, const FRotator& Rotation)
		{
			static FnCall Call("/Script/Engine.Controller.SetControlRotation");
			Call.Reset().Set("NewRotation", Rotation).Call(Controller);
		}

		inline bool LineOfSightTo(AController* Controller, AActor* Other)
		{
			static FnCall Call("/Script/Engine.Controller.LineOfSightTo");

			if (!Call.IsValid())
				return true;

			Call.Reset().Set("Other", Other).Set("ViewPoint", FVector()).Set("bAlternateChecks", false).Call(Controller);
			return Call.Get<bool>("ReturnValue", true);
		}

		inline void Jump(APawn* Pawn)
		{
			static auto JumpFn = FindObject<UFunction>(L"/Script/Engine.Character.Jump");

			if (JumpFn)
				Pawn->ProcessEvent(JumpFn);
		}

		inline void SetHidden(AActor* Actor, bool bHidden)
		{
			static FnCall Hidden("/Script/Engine.Actor.SetActorHiddenInGame");
			static FnCall Collision("/Script/Engine.Actor.SetActorEnableCollision");

			Hidden.Reset().Set("bNewHidden", bHidden).Call(Actor);
			Collision.Reset().Set("bNewActorEnableCollision", !bHidden).Call(Actor);
		}

		// 26.x: the bot controller's own trigger, which Fortnite's bots use. Same pawn function underneath, plus a step
		// on the pawn's active abilities.
		inline bool ControllerFire(AController* Controller, bool bStart)
		{
			// The class lives in FortniteAI on later seasons.
			static auto ControllerClass = HasServerFixes() ? AFortAthenaAIBotController::StaticClass() : nullptr;
			static std::string Path = FindObject<UClass>(L"/Script/FortniteAI.FortAthenaAIBotController") ? "/Script/FortniteAI.FortAthenaAIBotController." : "/Script/FortniteGame.FortAthenaAIBotController.";
			static FnCall Start(Path + "StartFire");
			static FnCall Stop(Path + "StopFire");

			if (!ControllerClass || !Controller || !Start.IsValid() || !Stop.IsValid() || !Controller->IsA(ControllerClass))
				return false;

			(bStart ? Start : Stop).Reset().Call(Controller);
			return true;
		}

		// Refills the magazine. 26.x keeps a second, hidden count that has to match, or the weapon stops firing once the
		// first magazine is gone; AmmoCount's OnRep copies it over.
		inline void SetAmmo(AFortWeapon* Weapon, int Ammo)
		{
			static FnCall OnRep("/Script/FortniteGame.FortWeapon.OnRep_AmmoCount");
			Weapon->GetAmmoCount() = Ammo;

			if (HasServerFixes() && OnRep.IsValid())
				OnRep.Reset().Set<int>("OldAmmoCount", 0).Call(Weapon);
		}

		// Would the weapon fire now (1/0), or -1 when this build can't say.
		inline int CanFire(AFortWeapon* Weapon)
		{
			static FnCall Call("/Script/FortniteGame.FortWeapon.CanFire");

			if (!Weapon || !Call.IsValid())
				return -1;

			Call.Reset().Set<bool>("bPrimaryFire", true).Call(Weapon);
			return Call.Get<bool>("ReturnValue", false) ? 1 : 0;
		}

		inline float LastFireTime(AFortWeapon* Weapon)
		{
			static FnCall Call("/Script/FortniteGame.FortWeapon.GetLastFireTime");

			if (!Weapon || !Call.IsValid())
				return -1.f;

			Call.Reset().Call(Weapon);
			return Call.Get<float>("ReturnValue", -1.f);
		}

		inline void StartFire(AFortPawn* Pawn)
		{
			static FnCall Call("/Script/FortniteGame.FortPawn.PawnStartFire");
			Call.Reset().Set("FireModeNum", (uint8)0).Call(Pawn);
		}

		inline void StopFire(AFortPawn* Pawn)
		{
			static FnCall Call("/Script/FortniteGame.FortPawn.PawnStopFire");
			Call.Reset().Set("FireModeNum", (uint8)0).Call(Pawn);
		}

		// 0 = none, 1 = walking, 3 = falling, 6 = custom (skydiving / gliding in Fortnite).
		inline uint8 GetMovementMode(APawn* Pawn)
		{
			static int CharacterMovementOffset = Pawn->GetOffset("CharacterMovement", false);

			if (CharacterMovementOffset == -1)
				return 0;

			auto Movement = Pawn->Get<UObject*>(CharacterMovementOffset);

			if (!Movement)
				return 0;

			static int MovementModeOffset = Movement->GetOffset("MovementMode", false);
			return MovementModeOffset == -1 ? 0 : Movement->Get<uint8>(MovementModeOffset);
		}

		// Starts a skydive at the pawn's location, the same way respawn modes put players back in the sky.
		inline bool StartSkydive(AFortPlayerPawn* Pawn, float HeightAboveGround)
		{
			static FnCall TeleportToSkyDive("/Script/FortniteGame.FortPlayerPawnAthena.TeleportToSkyDive");

			if (TeleportToSkyDive.IsValid())
			{
				TeleportToSkyDive.Reset().Set("HeightAboveGround", HeightAboveGround).Call(Pawn);
				return true;
			}

			static FnCall BeginSkydiving("/Script/FortniteGame.FortPlayerPawn.BeginSkydiving");

			if (BeginSkydiving.IsValid())
			{
				BeginSkydiving.Reset().Set("bFromBus", true).Call(Pawn);
				return true;
			}

			return false;
		}

		constexpr uint8 Gliding = 3, Freefall = 4;

		// The game's own kind of movement while the movement mode is custom (6), else 0.
		inline uint8 GetCustomMode(AFortPlayerPawn* Pawn)
		{
			static int MovementOffset = Pawn->GetOffset("CharacterMovement", false);
			auto Movement = MovementOffset == -1 ? nullptr : Pawn->Get<UObject*>(MovementOffset);

			if (!Movement || GetMovementMode(Pawn) != 6)
				return 0;

			static int CustomOffset = Movement->GetOffset("CustomMovementMode", false);
			return CustomOffset == -1 ? 0 : Movement->Get<uint8>(CustomOffset);
		}

		inline bool OpenGlider(AFortPlayerPawn* Pawn)
		{
			auto Open = Pawn->FindFunction("BP_OpenParachute");

			if (!Open)
				return false;

			Pawn->ProcessEvent(Open);
			return true;
		}

		// A plain BeginSkydiving, for when TeleportToSkyDive left the pawn falling.
		inline bool BeginSkydiving(AFortPlayerPawn* Pawn)
		{
			static FnCall Call("/Script/FortniteGame.FortPlayerPawn.BeginSkydiving");

			if (!Call.IsValid())
				return false;

			Call.Reset().Set("bFromBus", true).Call(Pawn);
			return true;
		}

		// The movement component's velocity, or null.
		inline FVector* GetVelocityPtr(APawn* Pawn)
		{
			static int MovementOffset = Pawn->GetOffset("CharacterMovement", false);
			auto Movement = MovementOffset == -1 ? nullptr : Pawn->Get<UObject*>(MovementOffset);

			if (!Movement)
				return nullptr;

			static int VelocityOffset = Movement->GetOffset("Velocity", false);
			return VelocityOffset == -1 ? nullptr : Movement->GetPtr<FVector>(VelocityOffset);
		}

		// Out of skydiving, gliding or another of the game's own movements; it falls and lands like after a jump.
		inline bool StartFalling(AFortPlayerPawn* Pawn)
		{
			static FnCall Call("/Script/Engine.CharacterMovementComponent.SetMovementMode");
			static int MovementOffset = Pawn->GetOffset("CharacterMovement", false);
			auto Movement = MovementOffset == -1 ? nullptr : Pawn->Get<UObject*>(MovementOffset);

			if (!Movement || !Call.IsValid())
				return false;

			Call.Reset().Set("NewMovementMode", (uint8)3).Set("NewCustomMode", (uint8)0).Call(Movement);
			return true;
		}

		// Sent to every player, however far away.
		inline void SetAlwaysRelevant(AActor* Actor, bool bValue)
		{
			static int Offset = Actor->GetOffset("bAlwaysRelevant", false);

			if (Offset == -1)
				return;

			static auto Mask = GetFieldMask(Actor->GetProperty("bAlwaysRelevant", false));
			Actor->SetBitfieldValue(Offset, Mask, bValue);
		}

		inline AActor* GetLastHitBy(APawn* Pawn)
		{
			static int LastHitByOffset = Pawn->GetOffset("LastHitBy", false);
			return LastHitByOffset == -1 ? nullptr : Pawn->Get<AActor*>(LastHitByOffset);
		}

		inline bool IsAIController(AController* Controller)
		{
			static auto AIControllerClass = FindObject<UClass>(L"/Script/AIModule.AIController");
			return Controller && AIControllerClass && Controller->IsA(AIControllerClass);
		}

		// AIController.MoveToLocation: moves through the path following component (navmesh when bUsePathfinding),
		// which drives CharacterMovement with a requested velocity instead of the input vector.
		// Returns 0 failed, 1 already at goal, 2 request accepted.
		inline uint8 MoveToLocation(AController* Controller, const FVector& Destination, bool bUsePathfinding)
		{
			static FnCall Call("/Script/AIModule.AIController.MoveToLocation");

			if (!Call.IsValid() || !IsAIController(Controller))
				return 0;

			Call.Reset()
				.Set("Dest", Destination)
				.Set("AcceptanceRadius", 40.f)
				.Set("bStopOnOverlap", true)
				.Set("bUsePathfinding", bUsePathfinding)
				.Set("bProjectDestinationToNavigation", bUsePathfinding)
				.Set("bCanStrafe", true)
				.Set("FilterClass", (UClass*)nullptr)
				.Set("bAllowPartialPath", true)
				.Call(Controller);

			return Call.Get<uint8>("ReturnValue", 0);
		}

		inline void StopMovement(AController* Controller)
		{
			static FnCall Call("/Script/AIModule.AIController.StopMovement");

			if (IsAIController(Controller))
				Call.Reset().Call(Controller);
		}

		// Last resort: slide the pawn along the ground with a sweep, so it still can't walk through walls.
		inline void SweepStep(AActor* Actor, const FVector& Delta)
		{
			static FnCall Call("/Script/Engine.Actor.K2_AddActorWorldOffset");
			Call.Reset().Set("DeltaLocation", Delta).Set("bSweep", true).Set("bTeleport", false).Call(Actor);
		}

		template <typename T>
		inline T CallReturn(UObject* Object, const std::string& FnPath, T Default = T())
		{
			FnCall Call(FnPath);

			if (!Call.IsValid() || !Object)
				return Default;

			Call.Call(Object);
			return Call.Get<T>("ReturnValue", Default);
		}
	}

	// How bots move. Some builds ignore AddMovementInput on bot pawns (26.30 did: bots jumped in place forever), so
	// the bots try each method in turn until one of them actually moves a bot, then stick with it for the match.
	enum class EMoveMethod : uint8
	{
		Input,        // Pawn.AddMovementInput, like a player's stick.
		PathFollow,   // AIController.MoveToLocation on the navmesh (what Epic's bots use).
		DirectFollow, // AIController.MoveToLocation without pathfinding (no navmesh needed).
		Sweep,        // Slide the pawn with a sweep. No walk animation, only if nothing else works.
	};

	inline EMoveMethod MoveMethod = EMoveMethod::Input;
	inline bool bMoveMethodConfirmed = false;
	inline float MoveMethodStartTime = -1.f;
	inline int MoveMethodTries = 0;

	inline const char* MoveMethodName(EMoveMethod Method)
	{
		switch (Method)
		{
		case EMoveMethod::Input: return "AddMovementInput";
		case EMoveMethod::PathFollow: return "MoveToLocation (navmesh)";
		case EMoveMethod::DirectFollow: return "MoveToLocation (direct)";
		case EMoveMethod::Sweep: return "sweep";
		}

		return "?";
	}

	struct Bot
	{
		AController* Controller = nullptr;
		AFortPlayerPawnAthena* Pawn = nullptr;
		AFortPlayerStateAthena* PlayerState = nullptr;
		AFortInventory* Inventory = nullptr;

		EBotState State = EBotState::Warmup;
		float NextThinkTime = 0.f;

		// Bus and drop.
		float JumpTime = 0.f;
		float SkydiveStartTime = 0.f;
		FVector DropLocation;
		bool bDropPicked = false;      // DropLocation was chosen when it boarded, and it jumps where the bus passes it.
		bool bFromBus = false;         // Jumped out of the bus where players can see it, so it has a long way down.
		bool bSkydiveChecked = false;
		double GliderHeight = 0.0;     // Over its drop spot: the glider opens here.
		float GliderTryTime = 0.f;     // Next try at opening it.
		bool bGliderOpen = false;
		float ThankTime = -1.f;        // When it thanks the bus driver, or -1.
		int FollowIndex = -1;          // The player's pawn it lands near, or -1.
		float NextFollowTime = 0.f;

		// Movement.
		FVector MoveTarget;
		bool bHasMoveTarget = false;
		FVector LastPosition;
		float LastProgressTime = 0.f;
		int StuckCount = 0;
		FVector MoveAnchor;            // Where the bot was when the current move method started for it.
		bool bMoveAnchorSet = false;
		FVector LastMoveToDestination; // Last MoveToLocation request, so it isn't re-sent every frame.
		float LastMoveToTime = -100.f;
		float LastSweepTime = 0.f;

		// Lost-pawn recovery: where the bot last was, and how often its pawn vanished without it dying.
		FVector LastKnownLocation;
		int PawnLossCount = 0;

		// Falling safety net: the last place the bot stood, and since when it has been falling.
		FVector LastGroundLocation;
		bool bHasGroundLocation = false;
		float FallingSince = -1.f;

		// Looting.
		ABuildingContainer* TargetContainer = nullptr; // Set through SetContainer.
		int TargetContainerIndex = -1;
		float LootingGiveUpTime = 0.f;

		// Combat.
		AFortPawn* Target = nullptr; // Set through SetTarget.
		int TargetIndex = -1;
		float TargetSpottedTime = 0.f;
		float NextBurstToggle = 0.f;
		bool bFiring = false;
		bool bHasWeapon = false;
		bool bLoggedPickup = false;
		int Faults = 0;               // Crashes caught while this bot was thinking (RunGuarded).
		bool bInPlayersLeft = false;  // We added it to PlayersLeft (the game only counts its own bots in PlayerBotsLeft).
		float LastHitTime = -1.f;     // Last hit from OnPawnHit; Mind.LastAttacker is who did it.
		// Who and what that hit was. Kept because by the time the bot is seen dead, the shooter may be dead or hold another gun.
		AFortPlayerStateAthena* LastHitState = nullptr;
		int LastHitStateIndex = -1;
		UObject* LastHitWeapon = nullptr; // Its item definition.
		int LastHitWeaponIndex = -1;
		float LastFallTime = -100.f;      // When its last real fall ended.
		float BlastHealth = 0.f, HurtTime = -1.f; // Health last frame, and when it dropped (fishbots_blasts.h).
		float DeathSeenTime = -1.f;   // Health reached 0, still waiting for the hit that did it.

		// Skill profile and memory used by the brain (fishbots_brain.h).
		BotMind Mind;

		// Object array slots, to tell a live pointer from one the GC freed (session restart, level unload).
		int ControllerIndex = -1;
		int PawnIndex = -1;

		// Fortnite's own bot AI (fishbots_native.h): the game's behaviour tree drives this bot once it is on the
		// ground; our brain only handles the bus, deaths and kill credit for it.
		bool bNative = false;
		UClass* PawnClass = nullptr;  // Pawn class to respawn with (the native bot pawn), or null for ours.
		int PawnClassIndex = -1;      // Its object array slot; read it through NativeAI::GetLivePawnClass.
		float NativeStartTime = -1.f; // When the behaviour tree last started, for the "is it doing anything" check.
		FVector NativeStartLocation;
		bool bNativeChecked = false;
		bool bTreePaused = false;     // Our brain is driving this native bot for now (NativeAI::Drive).
		float LandedTime = 0.f;
		float LastBlastHitTime = -1.f; // One shotgun blast can come in as several hits.
		float KeepBrainUntil = -1.f;  // Our brain stays in control until then, so the bot doesn't flip between the two.

		// Stuck rescue and collision check (fishbots_stuck.h).
		FVector StuckAnchor;
		float StuckSince = -1.f;
		FVector AreaAnchor;            // The same for a wider area: moving about in it without getting anywhere.
		float AreaSince = -1.f;
		bool bAreaWalkedOff = false;
		float LastShotTime = -100.f;   // Its gun really fired, not only the trigger pulled.
		float NoFightUntil = -1.f;     // It left a fight that went nowhere and walks first.
		// Walking around in the lobby (TickLobby).
		FVector LobbyHome;
		float LobbySince = -1.f, LobbyPauseUntil = 0.f, LobbyGoalTime = 0.f;
		bool bLobbyOurs = false;
		int PutBacks = 0;              // Times it kept falling on its way down from the bus.
		// Breaking what's in its way (fishbots_smash.h).
		AActor* SmashActor = nullptr;
		int SmashIndex = -1;
		float SmashSince = 0.f, SmashHitTime = 0.f, SmashSwingTime = -1.f, SmashHealth = 0.f, SmashYaw = 0.f, SmashPitch = 0.f, NextSmashTime = 0.f;
		bool bSmashWorked = false, bSmashDirect = false;
		FVector BlockedAnchor;         // Where it stopped getting on, and since when.
		float BlockedSince = -1.f;
		int PushingCount = 0;
		std::vector<int> Unbreakable;  // Object array slots of things its pickaxe did nothing to.
		float WalkOffUntil = -1.f;    // Our brain walks the bot away from where it's stuck until then.
		float NextRescueTime = -1.f;
		bool bLeftLandingSpot = false; // It got away from where it came down.
		FVector AirAnchor;             // Hanging still without walking (Stuck::FinishLanding), and since when.
		float AirSince = -1.f;
		FVector LastStepLocation;
		float LastStepTime = -1.f;
		// Paths and view (fishbots_nav.h).
		std::vector<FVector> Path;
		size_t PathIndex = 0;
		FVector PathGoal;
		float PathTime = -100.f;
		bool bPathPartial = false;    // The path ends before the goal: no way in.
		bool bPathEnded = false;      // The bot is at the end of such a path.
		// On its way to a bounce plant or launch pad, or thrown by it (fishbots_mobility.h).
		bool bBouncing = false, bInBounce = false;
		int BounceKind = 0;
		FVector BounceWhere, BounceGoal;
		float BounceUntil = -1.f, BounceTouch = -1.f, NextBounceTime = -1.f;
		FVector LedgeGoal;            // Just past an edge it's about to drop off, and until when it tries.
		float LedgeUntil = -1.f, NextLedgeSearch = -1.f;
		double LedgeFromZ = 0.0;
		double DetourAngle = 0.0;     // With no route: the way that is free, until then.
		float DetourUntil = -1.f;
		std::vector<int> SkippedContainers; // Object array slots of chests it couldn't get to.
		bool bViewOurs = false;
		float Heading = -1000.f;         // Which way it's travelling, in degrees; new goals lie roughly ahead. -1000: none yet.
		double PathSide = 0.0;           // The side it goes around things on, so it doesn't try the other one from every new spot.
		bool bSideLeg = false;           // Its path is a way around, not towards the goal.
		int BadWays = 0;                 // Ways in a row it dropped because they led past a known bad place (badspots.h).
		std::vector<std::pair<float, FVector>> Trail; // Where it was, every 2 seconds (fishbots_stuck.h, pacing).
		FVector LastStuckSpot;           // Where it was last walked away from.
		bool bWasStuck = false;
		int Returns = 0;                 // How often it came back to a spot lately.
		float LastReturnTime = -100.f, PaceUntil = -1.f;
		int BackwardSteps = 0;           // In a row (fishbots_stuck.h).
		float FaceWalkUntil = -1.f;      // We make Fortnite's AI look where it walks until then.
		bool bViewFollowedPawn = false;
		float LookAtYaw = 0.f, LookAtUntil = -1.f; // Looks this way while walking (shots came from there).
		float NextGlanceTime = -1.f, GlanceYaw = 0.f, GlancePitch = 0.f;
		// Aiming down sights (Brain::SetScoped).
		bool bScoped = false;
		int ScopedPawnIndex = -1, ScopedWeaponIndex = -1; // What it is scoped with; a new pawn or gun starts over.
		float ScopedSince = 0.f;
		float WantScopeUntil = -1.f;  // Nobody asked for it since then: lower the gun.
		float ScopeBreakUntil = -1.f; // Lowers the gun for a moment after a sniper shot.
		bool bScopeChecked = false;
		FVector DoorCheckLocation;    // Where the bot was at the last door check.
		UObject* StreamingSource = nullptr;
		int StreamingSourceIndex = -1;
		int SkinPawnIndex = -1;       // The pawn that got its skin (botskins26.h).
		int StreamingPawnIndex = -1;  // The pawn the map is being loaded around.

		bool IsAlive() const { return State != EBotState::Dead; }
	};

	inline std::vector<Bot*> AllBots;

	// The world the current bots live in; a different or freed world means the session restarted.
	inline UObject* BotsWorld = nullptr;
	inline int BotsWorldIndex = -1;

	// True when Object is still the object in its object array slot (not freed and reused by the GC).
	inline bool IsLive(UObject* Object, int Index)
	{
		return Object && Index >= 0 && GetObjectByIndex(Index) == Object;
	}

	inline bool HasLivePawn(Bot* B)
	{
		return B->Pawn && IsLive(B->Pawn, B->PawnIndex) && !B->Pawn->IsActorBeingDestroyed();
	}

	inline void SetBotPawn(Bot* B, AFortPlayerPawnAthena* Pawn)
	{
		B->Pawn = Pawn;
		B->PawnIndex = Pawn ? Pawn->InternalIndex : -1;
		AI26::RegisterInvoker(Pawn); // 26.x: the navmesh is only built around bots.
	}

	// Every object a bot keeps between ticks is set through these, with its object array slot, so ForgetFreedRefs
	// can drop it once the GC frees it (players leaving, world partition cells unloading chests, used-up items).
	inline void SetTarget(Bot* B, AFortPawn* Target)
	{
		B->Target = Target;
		B->TargetIndex = Target ? Target->InternalIndex : -1;
	}

	inline void SetContainer(Bot* B, ABuildingContainer* Container)
	{
		B->TargetContainer = Container;
		B->TargetContainerIndex = Container ? Container->InternalIndex : -1;
	}

	inline void SetLastEnemy(Bot* B, AFortPawn* Enemy)
	{
		B->Mind.LastEnemy = Enemy;
		B->Mind.LastEnemyIndex = Enemy ? Enemy->InternalIndex : -1;
	}

	inline void SetLastAttacker(Bot* B, AFortPawn* Attacker)
	{
		B->Mind.LastAttacker = Attacker;
		B->Mind.LastAttackerIndex = Attacker ? Attacker->InternalIndex : -1;
	}

	// Set once the damage cue hook has seen a hit: from then on hits are known, so nobody has to guess who did it.
	inline bool bHitsKnown = false;

	// Shots fired by bots our brain drives, and hits by bots, for the log.
	// Kept per kind of weapon (Brain::EWeaponRole).
	inline int ShotsCounted[16] = {}, HitsCounted[16] = {};

	// The same for shotguns: whole blasts, and single pellets.
	inline int BlastsCounted = 0, BlastHitsCounted = 0, PelletsCounted = 0, PelletHitsCounted = 0;

	// How many pellets one shot of this gun fires, or 1 when this build can't say.
	inline int PelletsPerShot(UFortWeaponItemDefinition* Def)
	{
		static int Offset = FindOffsetStruct("/Script/FortniteGame.FortRangedWeaponStats", "BulletsPerCartridge", false);
		auto Row = Def ? (uint8*)Def->GetStatsRow() : nullptr;
		return Row && Offset > 0 ? (std::max)(1, *(int*)(Row + Offset)) : 1;
	}

	// Counts a hit by any other gun. In fishbots_stuck.h.
	inline void CountHit(Bot* B);

	// Counts and logs a hit by a bot's shotgun. False when the bot holds another weapon. In fishbots_stuck.h.
	inline bool CountShotgunHit(Bot* B, AFortPawn* Victim, float Damage);

	namespace Stuck { inline void LogHitOnPlayer(Bot* B, AFortPawn* Victim); } // fishbots_stuck.h

	// Remembers who hit this bot and with what, for the kill and the kill feed.
	inline void CreditHit(Bot* B, AFortPawn* Shooter, UObject* Weapon)
	{
		static int StateOffset = Shooter->GetOffset("PlayerState", false);
		auto State = StateOffset == -1 ? nullptr : Cast<AFortPlayerStateAthena>(Shooter->Get<UObject*>(StateOffset));

		bHitsKnown = true;
		SetLastAttacker(B, Shooter);
		B->LastHitTime = Now();
		B->LastHitState = State;
		B->LastHitStateIndex = State ? State->InternalIndex : -1;
		B->LastHitWeapon = Weapon;
		B->LastHitWeaponIndex = Weapon ? Weapon->InternalIndex : -1;
	}

	namespace Blasts // fishbots_blasts.h
	{
		inline void Tick(float Time);
		inline void Watch(Bot* B, float Time);
		inline void OnCue(AFortPawn* Shooter, const FVector& Where);
		inline void OnBuildingHit(AActor* Building, AActor* Causer);
		inline void OnProjectile(AActor* Projectile);
	}

	namespace Shots28 // fishbots_shots28.h
	{
		inline void Tick();
		inline void OnBotShot(Bot* B, AFortWeapon* Weapon, int Rounds);
		inline bool OnWeaponHit(UObject* Object, UFunction* Function, void* Parameters);
	}

	// Called for every hit the server sends (FortPawn.cpp). Kills go to the last pawn that really hit the bot.
	inline void (*OnAnyHit)(AFortPawn* Shooter, AFortPawn* Victim) = nullptr; // npckill26.h

	inline void OnPawnHit(AFortPawn* Shooter, AFortPawn* Victim, float Damage, bool bHead = false)
	{
		if (OnAnyHit)
			OnAnyHit(Shooter, Victim);

		if (!Shooter || !Victim || Shooter == Victim)
			return;

		bHitsKnown = true;

		for (auto B : AllBots)
		{
			if (B->Pawn == Victim)
			{
				auto Weapon = Shooter->GetCurrentWeapon();
				CreditHit(B, Shooter, Weapon ? Weapon->GetWeaponData() : nullptr);
			}
			else if (B->Pawn == Shooter)
			{
				static int Logged = 0;

				if (bHead)
					CountTierHead(B->Mind.Skill.Tier);

				if (!CountShotgunHit(B, Victim, Damage))
					CountHit(B);

				if (std::none_of(AllBots.begin(), AllBots.end(), [&](Bot* Other) { return Other->Pawn == Victim; }))
					Stuck::LogHitOnPlayer(B, Victim);

				if (Logged++ < 40)
					LOG_INFO(LogBots, "FishBots: {} hit {}.", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", Victim->GetName());
			}
		}
	}

	inline void SetHealingItem(Bot* B, UFortItem* Item)
	{
		B->Mind.HealingItem = Item;
		B->Mind.HealingItemIndex = Item ? ((UObject*)Item)->InternalIndex : -1;
	}

	// Drops every kept pointer whose object was freed. Runs at the start of each bot tick, before anything reads them.
	inline void ForgetFreedRefs(Bot* B)
	{
		if (B->Target && !IsLive(B->Target, B->TargetIndex)) SetTarget(B, nullptr);

		// A chest unloaded with its piece of the map can have a wall in its place by now: same memory, same slot.
		if (B->TargetContainer && (!IsLive(B->TargetContainer, B->TargetContainerIndex) || !B->TargetContainer->IsA(ABuildingContainer::StaticClass())))
			SetContainer(B, nullptr);

		if (B->Mind.LastEnemy && !IsLive(B->Mind.LastEnemy, B->Mind.LastEnemyIndex)) SetLastEnemy(B, nullptr);
		if (B->Mind.LastAttacker && !IsLive(B->Mind.LastAttacker, B->Mind.LastAttackerIndex)) SetLastAttacker(B, nullptr);
		if (B->Mind.HealingItem && !IsLive((UObject*)B->Mind.HealingItem, B->Mind.HealingItemIndex)) SetHealingItem(B, nullptr);
	}
	inline bool bFilledThisMatch = false;

	// Lobby fill schedule: wait FillDelayMin..Max seconds after the first player, then spawn bots evenly over
	// FillDuration seconds, then ask for the match to start.
	inline bool bFillScheduled = false;
	inline float FillStartTime = 0.f;
	inline int FillTotal = 0;
	inline int FillSpawned = 0;
	inline bool bStartMatchRequested = false;
	inline std::vector<FVector> CachedDropSpots;
	inline void AdjustBotCounters(AFortGameStateAthena* GameState, int Delta);

	inline UClass* GetControllerClass()
	{
		return AFortAthenaAIBotController::StaticClass();
	}

	inline UClass* GetPawnClass()
	{
		static auto BlueprintGeneratedClassClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		static UClass* PawnClass = nullptr;

		if (!PawnClass)
			PawnClass = LoadObject<UClass>(L"/Game/Athena/PlayerPawn_Athena.PlayerPawn_Athena_C", BlueprintGeneratedClassClass);

		return PawnClass;
	}

	inline bool IsBotController(AActor* Actor)
	{
		for (auto Bot : AllBots)
		{
			if (Bot->Controller == Actor)
				return true;
		}
		return false;
	}

	inline Bot* FindBotByPawn(AActor* Pawn)
	{
		for (auto Bot : AllBots)
		{
			if (Bot->Pawn == Pawn)
				return Bot;
		}
		return nullptr;
	}

	inline int CountAliveBots()
	{
		int Count = 0;

		for (auto Bot : AllBots)
		{
			if (Bot->IsAlive())
				Count++;
		}

		return Count;
	}

	// GameMode::AliveBots (C2+) is how the native elimination code counts bots towards the teams left, so a match
	// does not end while bots are still alive.
	inline TArray<AController*>* GetAliveBotsArray()
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		static int AliveBotsOffset = GameMode->GetOffset("AliveBots", false);
		return AliveBotsOffset == -1 ? nullptr : GameMode->GetPtr<TArray<AController*>>(AliveBotsOffset);
	}

	inline FString NextBotName()
	{
		return TakeBotName(L"FishBot"); // From botnames.h, never a name somebody in the match has.
	}

	inline void GiveStartingInventory(Bot* NewBot, bool bGiveItems = true)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());

		static int InventoryOffset = NewBot->Controller->GetOffset("Inventory", false);

		if (InventoryOffset == -1)
		{
			LOG_WARN(LogBots, "FishBots: the bot controller has no Inventory property on this build.");
			return;
		}

		auto& Inventory = NewBot->Controller->Get<AFortInventory*>(InventoryOffset);

		if (!Inventory)
		{
			static auto FortInventoryClass = FindObject<UClass>(L"/Script/FortniteGame.FortInventory");
			Inventory = GetWorld()->SpawnActor<AFortInventory>(FortInventoryClass, FTransform{}, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn, false, NewBot->Controller));

			if (Inventory)
				Inventory->GetInventoryType() = EFortInventoryType::World;
		}

		NewBot->Inventory = Inventory;

		if (!Inventory || !bGiveItems)
			return;

		auto& StartingItems = GameMode->GetStartingItems();

		for (int i = 0; i < StartingItems.Num(); ++i)
		{
			auto& StartingItem = StartingItems.at(i, FItemAndCount::GetStructSize());
			Inventory->AddItem(StartingItem.GetItem(), nullptr, StartingItem.GetCount());
		}

		// The pickaxe isn't in that list (players get theirs from their locker).
		if (!Inventory->GetPickaxeInstance())
		{
			auto Pickaxe = LoadObject<UFortWeaponItemDefinition>(L"/Game/Athena/Items/Weapons/WID_Harvest_Pickaxe_Athena_C_T01.WID_Harvest_Pickaxe_Athena_C_T01");

			if (Pickaxe)
			{
				Inventory->AddItem(Pickaxe, nullptr, 1);
			}
			else
			{
				LOG_WARN(LogBots, "FishBots: no default pickaxe on this build; bots start empty-handed.");
			}
		}

		Inventory->Update();
	}

	inline void ApplyRandomCosmetics(Bot* NewBot)
	{
		if (HasServerFixes()) // botskins26.h
			return;

		static std::vector<UFortItemDefinition*> AthenaHeroTypes;
		static std::vector<int> HeroTypeIndices; // Object array slots: a GC can free skins nobody wears.

		if (AthenaHeroTypes.empty())
		{
			auto AllHeroTypes = GetAllObjectsOfClass(FindObject<UClass>(L"/Script/FortniteGame.FortHeroType"));

			for (auto HeroType : AllHeroTypes)
			{
				if (HeroType->GetPathName().starts_with("/Game/Athena/Heroes/"))
				{
					AthenaHeroTypes.push_back((UFortItemDefinition*)HeroType);
					HeroTypeIndices.push_back(HeroType->InternalIndex);
				}
			}
		}

		UFortItemDefinition* HeroType = nullptr;

		while (!AthenaHeroTypes.empty() && !HeroType)
		{
			size_t Pick = std::rand() % AthenaHeroTypes.size();

			if (IsLive((UObject*)AthenaHeroTypes[Pick], HeroTypeIndices[Pick]))
			{
				HeroType = AthenaHeroTypes[Pick];
				break;
			}

			AthenaHeroTypes.erase(AthenaHeroTypes.begin() + Pick);
			HeroTypeIndices.erase(HeroTypeIndices.begin() + Pick);
		}

		if (!HeroType)
			return;

		static int HeroTypeOffset = NewBot->PlayerState->GetOffset("HeroType", false);

		if (HeroTypeOffset != -1)
			NewBot->PlayerState->Get(HeroTypeOffset) = HeroType;

		ApplyHID(NewBot->Pawn, HeroType, true);
	}

	inline int SaveFaultAddress(EXCEPTION_POINTERS* Info, void** OutAddress)
	{
		*OutAddress = Info->ExceptionRecord->ExceptionAddress;
		return Info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
	}

	// Runs one bot's tick. A bad memory access in it is caught and logged, so one broken bot doesn't end the match.
	inline bool RunGuarded(void (*Fn)(void*), void* Context, void** OutAddress)
	{
		__try
		{
			Fn(Context);
			return true;
		}
		__except (SaveFaultAddress(GetExceptionInformation(), OutAddress))
		{
			return false;
		}
	}

	inline __int64 GetOurModule()
	{
		HMODULE Module = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&SaveFaultAddress, &Module);
		return (__int64)Module;
	}

	// Separate function: no objects with destructors may live in a frame with __try.
	inline bool CallLinkAttributes(void* Fn, APawn* Pawn)
	{
		__try
		{
			((void(*)(APawn*))Fn)(Pawn);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// 24.40 to 26.30: a pawn uses the ability system, health and shield of its PlayerState through its own copies of the pointers.
	// Bot pawns didn't get them, so the game read their health as 1. This runs the game's own function that copies them.
	inline void LinkPlayerAttributes(AFortPlayerPawnAthena* Pawn)
	{
		// PlayerFn is the player pawn's version: calls BaseFn, then sets up more.
		struct FLinkFunctions { double Version; uint64 BaseFn, PlayerFn; int VirtualIndex; };
		static constexpr FLinkFunctions Builds[] = { { 24.40, 0x1430D3C, 0x19F1424, 0x1500 / 8 }, { 25.30, 0x15F2A94, 0x13910D0, 0x1518 / 8 }, { 26.30, 0x1DD2770, 0x1E00C20, 0x1528 / 8 } };

		static void* BaseFn = nullptr, *PlayerFn = nullptr;
		static int VirtualIndex = 0;

		for (auto& Build : Builds)
		{
			if (!BaseFn && RvaOnBuild(Build.Version, Build.BaseFn))
			{
				BaseFn = (void*)RvaOnBuild(Build.Version, Build.BaseFn);
				PlayerFn = (void*)RvaOnBuild(Build.Version, Build.PlayerFn);
				VirtualIndex = Build.VirtualIndex;
			}
		}

		if (!BaseFn || !Pawn)
			return;

		static int HealthSetOffset = Pawn->GetOffset("HealthSet", false);
		static int Logged = 0;

		// Already linked: running the setup twice isn't needed.
		static int SyncedOffset = Pawn->GetOffset("bHealthSynced", false);

		if (SyncedOffset != -1 && Pawn->ReadBitfieldValue(SyncedOffset, GetFieldMask(Pawn->GetProperty("bHealthSynced", false))))
			return;

		// Call the pawn's own version, and only one of the two we know.
		auto Fn = Pawn->VFTable[VirtualIndex];

		if (HealthSetOffset == -1 || (Fn != BaseFn && Fn != PlayerFn))
		{
			if (Logged++ < 3)
				LOG_WARN(LogBots, "FishBots: can't link a bot pawn's health (HealthSet at {}, function exe+0x{:x}).", HealthSetOffset, __int64(Fn) - __int64(GetModuleHandleW(0)));

			return;
		}

		bool bHadSet = Pawn->Get<UObject*>(HealthSetOffset) != nullptr;
		float Before = Pawn->GetHealth();
		bool bCalled = CallLinkAttributes(Fn, Pawn);

		if (Logged++ < 12 || !bCalled)
		{
			LOG_INFO(LogBots, "FishBots: linked {}'s health ({}): health set {} -> {}, health {:.0f} -> {:.0f}.", Pawn->GetName(), bCalled ? "ok" : "crashed",
				bHadSet ? "yes" : "no", Pawn->Get<UObject*>(HealthSetOffset) ? "yes" : "no", Before, Pawn->GetHealth());
		}
	}

	// The game fills in a player's speeds only when the pawn belongs to a real player: its reset skips bots and AI controllers
	// (ResetGameplayAttributes, 0xA2EE924 on 24.40). Bots in a plain player pawn had a walking speed of 0, so they ended up being
	// pushed along without a walk animation. Copies what is 0 from a real player's set. Fortnite's own bot pawns have theirs.
	// A player's values are kept in %TEMP%/FishMP/speeds-<version>.txt, for test matches without players.
	inline std::filesystem::path GetSpeedsFile()
	{
		std::error_code Error;
		return std::filesystem::temp_directory_path(Error) / "FishMP" / std::format("speeds-{:.2f}.txt", Fortnite_Version);
	}

	inline void GiveSpeeds(Bot* B)
	{
		if (!B->Pawn)
			return;

		struct FAttribute { void* VFTable; float Base, Current; };

		static int SetOffset = B->Pawn->GetOffset("MovementSet", false);

		auto GetSet = [](AActor* Pawn) -> UObject* { return Pawn && SetOffset != -1 ? Pawn->Get<UObject*>(SetOffset) : nullptr; };

		auto Set = GetSet(B->Pawn);
		static int RunOffset = Set ? Set->GetOffset("RunSpeed", false) : -2; // -2: no set to look at yet.

		if (Set && RunOffset == -2)
			RunOffset = Set->GetOffset("RunSpeed", false);

		if (!Set || RunOffset < 0 || Set->Get<FAttribute>(RunOffset).Current > 0.f)
			return;

		UObject* From = nullptr;
		auto& AlivePlayers = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num() && !From; ++i)
		{
			auto PC = AlivePlayers.at(i);
			auto Other = PC ? GetSet(PC->GetPawn()) : nullptr;

			if (Other && Other->ClassPrivate == Set->ClassPrivate && Other->Get<FAttribute>(RunOffset).Current > 0.f)
				From = Other;
		}

		static int Logged = 0, NoSource = 0;
		static std::map<int, float> Known; // Place in the set -> a player's value.
		static bool bFromPlayer = false, bLookedInFile = false;

		// Every attribute of the set starts with the same function table, that's how to find them all.
		void* Table = Set->Get<FAttribute>(RunOffset).VFTable;
		int Size = ((UStruct*)Set->ClassPrivate)->GetPropertiesSize(), Copied = 0;

		if (From && !bFromPlayer)
		{
			bFromPlayer = true;
			Known.clear();
			std::string All;

			for (int Offset = 0x28; Offset + (int)sizeof(FAttribute) <= Size; Offset += 8)
			{
				auto& Theirs = From->Get<FAttribute>(Offset);

				// Their own value first, the current one may be slowed down or sped up.
				if (float Value = Theirs.VFTable != Table ? 0.f : Theirs.Base != 0.f ? Theirs.Base : Theirs.Current; Value != 0.f)
				{
					Known[Offset] = Value;
					All += std::format("{} {}\n", Offset, Value);
				}
			}

			std::error_code Error;
			std::filesystem::create_directories(GetSpeedsFile().parent_path(), Error);
			std::ofstream(GetSpeedsFile(), std::ios::trunc) << All;
			std::replace(All.begin(), All.end(), '\n', ',');
			LOG_INFO(LogBots, "FishBots: a player's speeds on this build, by their place in the set: {}", All);
		}
		else if (!From && !bFromPlayer && !bLookedInFile)
		{
			bLookedInFile = true;
			std::ifstream File(GetSpeedsFile());
			int Offset = 0;
			float Value = 0.f;

			while (File >> Offset >> Value)
				Known[Offset] = Value;

			if (!Known.empty())
				LOG_INFO(LogBots, "FishBots: no player to copy a walking speed from, using {} values kept from an earlier match.", Known.size());
		}

		if (!Known.contains(RunOffset))
		{
			if (NoSource++ == 0)
				LOG_INFO(LogBots, "FishBots: bots have no walking speed on this build, and there's no player to copy it from yet.");

			return;
		}

		for (auto& [Offset, Value] : Known)
		{
			if (Offset < 0x28 || Offset % 8 || Offset + (int)sizeof(FAttribute) > Size)
				continue;

			auto& To = Set->Get<FAttribute>(Offset);

			if (To.VFTable != Table || To.Current != 0.f)
				continue;

			To.Base = To.Current = Value;
			Copied++;
		}

		if (Logged++ < 8)
			LOG_INFO(LogBots, "FishBots: {} had no walking speed, copied {} values from {} (run speed {:.0f} now).", B->Pawn->GetName(), Copied,
				bFromPlayer ? "a player" : "an earlier match", Set->Get<FAttribute>(RunOffset).Current);
	}

	// ControllerClassOverride/PawnClassOverride: the classes of Fortnite's own bots (fishbots_native.h).
	inline Bot* AdoptBot(AController* Controller, AFortPlayerPawnAthena* Pawn, const FVector& Location, UClass* PawnClassOverride, bool bFromGameSpawner);
	inline void LogBotState(Bot* B, const char* When, int& Logged);

	// BeforePossess: runs on the new controller before it takes the pawn (native bots set their skill sets there,
	// which the controller digests when it possesses).
	inline Bot* SpawnBot(const FVector& Location, UClass* ControllerClassOverride = nullptr, UClass* PawnClassOverride = nullptr, void (*BeforePossess)(AController*) = nullptr)
	{
		if (!IsAvailable())
		{
			LOG_WARN(LogBots, "FishBots is not available on {} ({}).", Fortnite_Version, SupportLabel());
			return nullptr;
		}

		if ((int)AllBots.size() >= MaxBots)
			return nullptr;

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		auto ControllerClass = ControllerClassOverride ? ControllerClassOverride : GetControllerClass();
		auto PawnClass = PawnClassOverride ? PawnClassOverride : GetPawnClass();

		if (!ControllerClass || !PawnClass)
		{
			LOG_ERROR(LogBots, "FishBots: missing bot classes (controller {}, pawn {}).", __int64(ControllerClass), __int64(PawnClass));
			return nullptr;
		}

		FTransform SpawnTransform{};
		SpawnTransform.Translation = Location;
		SpawnTransform.Scale3D = FVector(1, 1, 1);

		auto Controller = GetWorld()->SpawnActor<AController>(ControllerClass, FTransform{}, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
		auto Pawn = GetWorld()->SpawnActor<AFortPlayerPawnAthena>(PawnClass, SpawnTransform, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn));

		if (!Controller || !Pawn)
		{
			LOG_ERROR(LogBots, "FishBots: failed to spawn controller ({}) or pawn ({}).", __int64(Controller), __int64(Pawn));

			if (Controller) Controller->K2_DestroyActor();
			if (Pawn) Pawn->K2_DestroyActor();
			return nullptr;
		}

		// Pawns with AutoPossessAI (the native bot pawn) spawn their own controller; ours replaces it.
		static int PawnControllerOffset = Pawn->GetOffset("Controller", false);
		AActor* AutoController = PawnControllerOffset != -1 ? Pawn->Get<AActor*>(PawnControllerOffset) : nullptr;

		if (BeforePossess)
			BeforePossess(Controller);

		Controller->Possess(Pawn);

		if (AutoController && AutoController != Controller)
			AutoController->K2_DestroyActor();

		return AdoptBot(Controller, Pawn, Location, PawnClassOverride, false);
	}

	namespace Ids // fishbots_id.h
	{
		inline void Give(AActor* PlayerState);
		inline void ShowName(AActor* PlayerState);
	}

	// Turns a possessed controller and pawn into a match bot: name, team, squad, abilities, items, skin, player count.
	// bFromGameSpawner: the game's own AI spawner made them (fishbots_native.h) and already gave abilities and items;
	// whatever the game already registered (alive bots, player count) is not counted twice.
	inline Bot* AdoptBot(AController* Controller, AFortPlayerPawnAthena* Pawn, const FVector& Location, UClass* PawnClassOverride, bool bFromGameSpawner)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto PlayerState = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());

		if (!PlayerState)
		{
			LOG_ERROR(LogBots, "FishBots: the bot controller has no FortPlayerStateAthena.");
			Pawn->K2_DestroyActor();
			Controller->K2_DestroyActor();
			return nullptr;
		}

		auto NewBot = new Bot();
		NewBot->PawnClass = PawnClassOverride;
		NewBot->PawnClassIndex = PawnClassOverride ? PawnClassOverride->InternalIndex : -1;
		NewBot->Controller = Controller;
		NewBot->ControllerIndex = Controller->InternalIndex;
		SetBotPawn(NewBot, Pawn);

		if (!BotsWorld)
		{
			BotsWorld = GetWorld();
			BotsWorldIndex = BotsWorld ? BotsWorld->InternalIndex : -1;
		}
		NewBot->PlayerState = PlayerState;

		PlayerState->SetIsBot(true);
		Ids::Give(PlayerState); // Before the game member info below, which copies it.
		GameMode->ChangeName(Controller, NextBotName(), true);
		PlayerState->OnRep_PlayerName();

		PlayerState->GetTeamIndex() = AFortGameModeAthena::Athena_PickTeamHook(GameMode, 0, Controller);

		static int SquadIdOffset = PlayerState->GetOffset("SquadId", false);

		if (SquadIdOffset != -1)
			PlayerState->GetSquadId() = PlayerState->GetTeamIndex() - NumToSubtractFromSquadId;

		GameState->AddPlayerStateToGameMemberInfo(PlayerState);

		if (auto AbilitySet = bFromGameSpawner ? nullptr : GetPlayerAbilitySet())
		{
			if (auto AbilitySystemComponent = PlayerState->GetAbilitySystemComponent())
				AbilitySet->GiveToAbilitySystem(AbilitySystemComponent);
		}

		LinkPlayerAttributes(Pawn);
		Pawn->SetMaxHealth(100);
		Pawn->SetHealth(100);

		GiveStartingInventory(NewBot); // The spawner gives the bot loadout; the playlist items (pickaxe, mats) come from here.
		ApplyRandomCosmetics(NewBot);

		NewBot->Mind.Skill = RollSkill(Accuracy, ReactionTime);
		NewBot->Mind.LastHealthAndShield = 100.f;

		bool bAlreadyCounted = false;

		if (auto AliveBots = GetAliveBotsArray())
		{
			for (int i = 0; i < AliveBots->Num(); ++i)
			{
				if (AliveBots->at(i) == Controller)
					bAlreadyCounted = true;
			}

			if (!bAlreadyCounted)
				AliveBots->Add(Controller);
		}

		if (!bAlreadyCounted)
		{
			// On these builds the HUD shows PlayersLeft + PlayerBotsLeft (read from 24.40's exe; on 26.30 the game's own bots are
			// only in the second one and the number is right). In both, 95 bots were 190 players.
			NewBot->bInPlayersLeft = !HasServerFixes() || GameState->GetOffset("PlayerBotsLeft", false) == -1;

			if (NewBot->bInPlayersLeft)
				++GameState->GetPlayersLeft();

			GameState->OnRep_PlayersLeft();
			GameState->ForceNetUpdate(); // So clients see the new count.
			AdjustBotCounters(GameState, 1);
		}
		else
		{
			LOG_INFO(LogBots, "FishBots: the game already counted this bot as alive; not counting it again.");
		}

		NewBot->LastPosition = Location;
		NewBot->LastProgressTime = Now();
		NewBot->LastGroundLocation = Location; // Safety net target until it has stood somewhere.
		NewBot->bHasGroundLocation = true;
		NewBot->State = GameState->GetGamePhase() <= EAthenaGamePhase::Warmup ? EBotState::Warmup : EBotState::Roaming;

		AllBots.push_back(NewBot);

		LOG_INFO(LogBots, "FishBots: spawned {} on team {} ({} bots).", PlayerState->GetPlayerName().ToString(), (int)PlayerState->GetTeamIndex(), AllBots.size());

		static int Logged = 0;
		LogBotState(NewBot, "after spawning", Logged);
		return NewBot;
	}

	// Spawns a bot with Fortnite's own AI when that is on and works on this build, else one of ours
	// (fishbots_native.h).
	inline bool SpawnAnyBot(const FVector& Location);

	inline int SpawnBots(int Amount, const FVector* AroundLocation = nullptr)
	{
		static auto FortPlayerStartWarmupClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStartWarmup");
		TArray<AActor*> PlayerStarts;

		if (!AroundLocation && FortPlayerStartWarmupClass)
			PlayerStarts = UGameplayStatics::GetAllActorsOfClass(GetWorld(), FortPlayerStartWarmupClass);

		int Spawned = 0;

		for (int i = 0; i < Amount; ++i)
		{
			FVector Location;

			if (AroundLocation)
			{
				Location = *AroundLocation;
				Location.X += RandomRange(-600.f, 600.f);
				Location.Y += RandomRange(-600.f, 600.f);
				Location.Z += 200;
			}
			else if (PlayerStarts.Num() > 0)
			{
				Location = PlayerStarts.at(std::rand() % PlayerStarts.Num())->GetActorLocation();
				Location.Z += 100;
			}
			else
			{
				break;
			}

			if (SpawnAnyBot(Location))
				Spawned++;
		}

		PlayerStarts.Free();
		return Spawned;
	}

	inline void CacheDropSpots()
	{
		CachedDropSpots.clear();

		auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());

		for (int i = 0; i < Containers.Num(); ++i)
		{
			auto Container = Containers.at(i);

			if (Container && Container->GetName().find("Chest") != std::string::npos)
				CachedDropSpots.push_back(Container->GetActorLocation());
		}

		Containers.Free();

		LOG_INFO(LogBots, "FishBots: {} chests to drop at.", CachedDropSpots.size());
	}

	// 26.x keeps bots in their own replicated counter (PlayerBotsLeft) next to PlayersLeft; the HUD may read either.
	inline void AdjustBotCounters(AFortGameStateAthena* GameState, int Delta)
	{
		static int PlayerBotsLeftOffset = GameState->GetOffset("PlayerBotsLeft", false);
		static int TotalPlayersOffset = GameState->GetOffset("TotalPlayers", false);

		if (PlayerBotsLeftOffset != -1)
		{
			auto& BotsLeft = GameState->Get<int>(PlayerBotsLeftOffset);
			BotsLeft = (std::max)(0, BotsLeft + Delta);

			static auto OnRepFn = FindObject<UFunction>(L"/Script/FortniteGame.FortGameStateAthena.OnRep_PlayerBotsLeft");

			if (OnRepFn)
				GameState->ProcessEvent(OnRepFn);
		}

		if (TotalPlayersOffset != -1 && Delta > 0)
			GameState->Get<int>(TotalPlayersOffset) += Delta;

		// Each bot is its own team. Without this a human death logged "TeamsLeft: 1" and the launcher ended the match.
		GameState->GetTeamsLeft() = (std::max)(0, GameState->GetTeamsLeft() + Delta);

		GameState->ForceNetUpdate();
	}

	inline float NextCountsLogTime = -1.f; // Set after a death, so the counters are logged again 2s later.

	inline void LogCounts(const char* When)
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState)
			return;

		int BotsLeftOffset = GameState->GetOffset("PlayerBotsLeft", false);
		auto AliveBots = GetAliveBotsArray();
		LOG_INFO(LogBots, "FishBots: counts {}: PlayersLeft {}, PlayerBotsLeft {}, TeamsLeft {}, alive bots {}.", When, GameState->GetPlayersLeft(),
			BotsLeftOffset == -1 ? -1 : GameState->Get<int>(BotsLeftOffset), GameState->GetTeamsLeft(), AliveBots ? AliveBots->Num() : -1);
	}

	// What the bot really has (the first 12 of each moment): inventory, weapon and health.
	inline void LogBotState(Bot* B, const char* When, int& Logged)
	{
		if (Logged >= 12 || !B->Pawn)
			return;

		Logged++;
		static int SyncedOffset = B->Pawn->GetOffset("bHealthSynced", false);
		int Synced = SyncedOffset == -1 ? -1 : (int)B->Pawn->ReadBitfieldValue(SyncedOffset, GetFieldMask(B->Pawn->GetProperty("bHealthSynced", false)));
		auto Weapon = B->Pawn->GetCurrentWeapon();

		LOG_INFO(LogBots, "FishBots: {} {}: {} items{}, holds {}, health {:.0f}, shield {:.0f}, health synced {}.",
			B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", When, B->Inventory ? B->Inventory->GetItemList().GetItemInstances().Num() : 0,
			B->Inventory ? "" : " (no inventory)", Weapon ? Weapon->GetName() : "nothing", B->Pawn->GetHealth(), B->Pawn->GetShield(), Synced);
	}

	inline AActor* OverrideAircraft = nullptr; // Set by our own bus code on builds where the GameState has no aircraft (26.x).

	// The bus's straight line, set by aircraft26.h, so bots know when it passes the place they want.
	struct FBusPath
	{
		bool bValid = false;
		FVector Start;
		double DirX = 1, DirY = 0, Speed = 5000;
		float StartTime = 0.f, DropStart = 0.f, DropEnd = 0.f; // In Now() seconds.
	};

	inline FBusPath BusPath;

	inline void SetBotInAircraft(Bot* B, bool bInAircraft)
	{
		auto PlayerState = B->PlayerState;

		if (!PlayerState)
			return;

		static int Offset = PlayerState->GetOffset("bInAircraft", false);

		if (Offset == -1)
			return;

		static auto Mask = GetFieldMask(PlayerState->GetProperty("bInAircraft", false));
		PlayerState->SetBitfieldValue(Offset, Mask, bInAircraft);
	}

	inline AActor* GetAircraft()
	{
		if (OverrideAircraft)
			return OverrideAircraft;

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		static int AircraftsOffset = GameState->GetOffset("Aircrafts", false);

		if (AircraftsOffset != -1)
		{
			auto Aircrafts = GameState->GetPtr<TArray<AActor*>>(AircraftsOffset);
			return Aircrafts->Num() > 0 ? Aircrafts->at(0) : nullptr;
		}

		static int AircraftOffset = GameState->GetOffset("Aircraft", false);

		if (AircraftOffset != -1)
			return GameState->Get<AActor*>(AircraftOffset);

		// 26.x keeps the bus outside the game state (aircraft26.h spawns it): find it in the world, once a second.
		static AActor* Found = nullptr;
		static int FoundIndex = -1;
		static float NextSearch = 0.f;
		static auto AircraftClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAircraft");

		if (Found && !IsLive(Found, FoundIndex))
			Found = nullptr;

		if ((!Found || Found->IsActorBeingDestroyed()) && AircraftClass && Now() >= NextSearch)
		{
			NextSearch = Now() + 1.f;
			auto Aircrafts = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AircraftClass);
			Found = Aircrafts.Num() > 0 ? Aircrafts.at(0) : nullptr;
			FoundIndex = Found ? Found->InternalIndex : -1;
			Aircrafts.Free();
		}

		return Found;
	}

	inline bool GetSafeZone(FVector& OutCenter, float& OutRadius)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto Indicator = GameMode->GetSafeZoneIndicator();

		if (!Indicator)
			return false;

		static int NextCenterOffset = Indicator->GetOffset("NextCenter", false);
		static int NextRadiusOffset = Indicator->GetOffset("NextRadius", false);

		if (NextCenterOffset == -1 || NextRadiusOffset == -1)
			return false;

		OutCenter = Indicator->Get<FVector>(NextCenterOffset);
		OutRadius = Indicator->Get<float>(NextRadiusOffset);

		if (OutRadius > 0)
			return true;

		// The last circle closes completely: there is still somewhere to go until it has.
		static int RadiusOffset = Indicator->GetOffset("Radius", false);
		return RadiusOffset != -1 && Indicator->Get<float>(RadiusOffset) > 0;
	}

	// Is this spot in the storm right now (outside the current circle, not the next one)?
	inline bool IsInStorm(const FVector& Location)
	{
		auto Indicator = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetSafeZoneIndicator();

		if (!Indicator)
			return false;

		static int RadiusOffset = Indicator->GetOffset("Radius", false);
		static int FinishOffset = Indicator->GetOffset("SafeZoneFinishShrinkTime", false);

		// No times yet: the circle isn't running.
		if (RadiusOffset == -1 || FinishOffset == -1 || Indicator->Get<float>(FinishOffset) <= 0)
			return false;

		return Dist2D(Location, Indicator->GetActorLocation()) > Indicator->Get<float>(RadiusOffset);
	}

	// Equips a weapon and logs what the pawn really holds afterwards (the first ones, and every failure up to a limit).
	inline void EquipAndLog(Bot* B, UFortWeaponItemDefinition* Def, const FGuid& Guid)
	{
		static int Logged = 0, Failed = 0;
		B->Pawn->EquipWeaponDefinition(Def, Guid);
		auto Held = B->Pawn->GetCurrentWeapon();
		bool bHeld = Held && Held->GetWeaponData() == Def;
		auto Name = B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : std::string("a bot");

		if (bHeld && Logged < 30)
		{
			Logged++;
			static int HandleOffset = Held->GetOffset("PrimaryAbilitySpecHandle", false); // -1 inside = no fire ability granted.
			LOG_INFO(LogBots, "FishBots: {} equipped {} (ammo {}, fire ability {}).", Name, Def->GetName(), Held->GetAmmoCount(),
				HandleOffset != -1 ? std::to_string(Held->Get<int>(HandleOffset)) : std::string("unknown"));
		}
		else if (!bHeld && Failed < 30)
		{
			Failed++;
			LOG_WARN(LogBots, "FishBots: {} tried to equip {} but holds {}.", Name, Def->GetName(), Held ? Held->GetName() : "nothing");
		}
	}

	namespace Brain
	{
		inline bool IsGun(UFortItemDefinition* Def);
	}

	// Equips the first gun in the bot's inventory (falls back to its pickaxe).
	inline void EquipBestWeapon(Bot* B)
	{
		if (!B->Inventory)
			return;

		static auto MeleeClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponItemDefinition");

		UFortItem* Best = nullptr;
		UFortItem* Melee = nullptr;
		auto& Items = B->Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Item = Items.at(i);
			auto Def = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

			if (!Def || !Def->IsA(WeaponClass))
				continue;

			if (MeleeClass && Def->IsA(MeleeClass))
			{
				Melee = Item;
				continue;
			}

			if (!Brain::IsGun(Def)) // Building pieces, the edit tool, heals.
				continue;

			Best = Item;
			break;
		}

		auto Chosen = Best ? Best : Melee;
		B->bHasWeapon = Best != nullptr;

		if (!Chosen)
			return;

		auto Def = (UFortWeaponItemDefinition*)Chosen->GetItemEntry()->GetItemDefinition();
		auto Current = B->Pawn->GetCurrentWeapon();

		if (Current && Current->GetWeaponData() == Def)
			return;

		EquipAndLog(B, Def, Chosen->GetItemEntry()->GetItemGuid());
	}

	// Every pickup on the map, looked up once for all bots: each bot used to search the whole world four times a second.
	struct FKnownPickup { AFortPickup* Pickup; int Index; };

	inline const std::vector<FKnownPickup>& GetPickups()
	{
		static std::vector<FKnownPickup> Known;
		static float LastLook = -1.f;
		float Time = Now();

		if (LastLook >= 0.f && Time >= LastLook && Time - LastLook < 0.25f)
			return Known;

		LastLook = Time;
		Known.clear();
		auto Pickups = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPickup::StaticClass());

		for (int i = 0; i < Pickups.Num(); ++i)
		{
			if (auto Pickup = (AFortPickup*)Pickups.at(i))
				Known.push_back({ Pickup, Pickup->InternalIndex });
		}

		Pickups.Free();
		return Known;
	}

	inline bool MakeRoomFor(Bot* B, UFortItemDefinition* Def, int Count); // Below, it needs the brain.

	// Moves pickups within reach into the bot's inventory (bots don't need the client-side pickup flow).
	inline void CollectNearbyPickups(Bot* B)
	{
		if (!B->Inventory)
			return;

		auto BotLocation = B->Pawn->GetActorLocation();
		bool bGotSomething = false;

		for (auto& [Pickup, Index] : GetPickups())
		{
			if (!IsLive(Pickup, Index) || Pickup->IsActorBeingDestroyed() || Dist3D(Pickup->GetActorLocation(), BotLocation) > 350)
				continue;

			auto Entry = Pickup->GetPrimaryPickupItemEntry();
			auto Def = Entry ? Entry->GetItemDefinition() : nullptr;

			if (!Def || !MakeRoomFor(B, Def, Entry->GetCount()))
				continue;

			auto Added = B->Inventory->AddItem(Def, nullptr, Entry->GetCount(), Entry->GetLoadedAmmo());

			if (Added.first.empty() && Added.second.empty()) // Full stack: leave it on the ground.
				continue;

			B->Inventory->KeepMods(Added.first, Entry);

			static int Logged = 0;

			if (Logged++ < 40)
				LOG_INFO(LogBots, "FishBots: {} picked up {}x {}.", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", Entry->GetCount(), Def->GetName());

			Pickup->K2_DestroyActor();
			bGotSomething = true;
		}

		if (bGotSomething)
		{
			B->Inventory->Update();
			EquipBestWeapon(B);

			if (!B->bLoggedPickup)
			{
				static int Logged = 0;
				B->bLoggedPickup = true;
				LogBotState(B, "after its first pickup", Logged);
			}
		}
	}

	inline ABuildingContainer* FindNearestContainer(Bot* B, double MaxDistance)
	{
		auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());
		auto BotLocation = B->Pawn->GetActorLocation();
		ABuildingContainer* Best = nullptr;
		double BestDistance = MaxDistance;

		for (int i = 0; i < Containers.Num(); ++i)
		{
			auto Container = (ABuildingContainer*)Containers.at(i);

			if (!Container || Container->IsAlreadySearched() || Container->IsActorBeingDestroyed())
				continue;

			// Walls, doors and parked cars can be containers too, without anything in them (27.11: bots went looting at walls).
			if (HasNewLoot() && Container->GetSearchLootTierGroup().ComparisonIndex.Value == 0)
				continue;

			if (std::find(B->SkippedContainers.begin(), B->SkippedContainers.end(), Container->InternalIndex) != B->SkippedContainers.end())
				continue;

			auto ContainerLocation = Container->GetActorLocation();

			// Only chests on the bot's own floor: it walks straight at them, so one on the floor below has it
			// pressing into the ceiling over it (feet through the floor, hopping until it gives up).
			if (std::abs(ContainerLocation.Z - BotLocation.Z) > 150)
				continue;

			double Distance = Dist3D(ContainerLocation, BotLocation);

			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = Container;
			}
		}

		Containers.Free();
		return Best;
	}

	// The nearest visible enemy (human or bot) within sight range.
	inline AFortPawn* FindTarget(Bot* B)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto BotLocation = B->Pawn->GetActorLocation();
		uint8 MyTeam = B->PlayerState->GetTeamIndex();

		AFortPawn* Best = nullptr;
		double BestDistance = SightRange;

		auto Consider = [&](AFortPawn* Candidate, AFortPlayerStateAthena* CandidateState) {
			if (!Candidate || !CandidateState || Candidate == B->Pawn || Candidate->IsActorBeingDestroyed())
				return;

			if (CandidateState->GetTeamIndex() == MyTeam || Candidate->GetHealth() <= 0)
				return;

			double Distance = Dist3D(Candidate->GetActorLocation(), BotLocation);

			if (Distance >= BestDistance)
				return;

			if (!Native::LineOfSightTo(B->Controller, Candidate))
				return;

			BestDistance = Distance;
			Best = Candidate;
		};

		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto PC = AlivePlayers.at(i);

			if (PC)
				Consider(PC->GetMyFortPawn(), Cast<AFortPlayerStateAthena>(PC->GetPlayerState()));
		}

		for (auto Other : AllBots)
		{
			if (Other != B && Other->IsAlive() && Other->State != EBotState::InBus && Other->State != EBotState::Skydiving)
				Consider(Other->Pawn, Other->PlayerState);
		}

		return Best;
	}

	// Logs, once, everything that decides whether AddMovementInput can move this bot.
	inline void LogMovementDiagnostics(Bot* B)
	{
		static bool bLogged = false;

		if (bLogged)
			return;

		bLogged = true;

		static FnCall AddInput("/Script/Engine.Pawn.AddMovementInput");
		auto Pawn = B->Pawn;
		int CharacterMovementOffset = Pawn->GetOffset("CharacterMovement", false);
		auto Movement = CharacterMovementOffset == -1 ? nullptr : Pawn->Get<UObject*>(CharacterMovementOffset);

		auto ReadFloat = [](UObject* Object, const std::string& Name) -> float {
			int Offset = Object ? Object->GetOffset(Name, false) : -1;
			return Offset == -1 ? -1.f : Object->Get<float>(Offset);
		};

		auto Pending = Native::CallReturn<FVector>(Pawn, "/Script/Engine.Pawn.GetPendingMovementInputVector");
		auto Velocity = Native::CallReturn<FVector>(Pawn, "/Script/Engine.Actor.GetVelocity");

		LOG_INFO(LogBots, "FishBots movement check ({}): AddMovementInput {} (WorldDirection @{}, ScaleValue @{}, bForce @{}), "
			"locally controlled {}, move input ignored {}, local role {}, AI controller {}, CharacterMovement {}, mode {}, "
			"MaxWalkSpeed {:.0f}, MaxAcceleration {:.0f}, pending input ({:.2f}, {:.2f}), velocity ({:.0f}, {:.0f}, {:.0f}).",
			Fortnite_Version, AddInput.IsValid() ? "found" : "MISSING", AddInput.Offset("WorldDirection"), AddInput.Offset("ScaleValue"), AddInput.Offset("bForce"),
			Native::CallReturn<bool>(Pawn, "/Script/Engine.Pawn.IsLocallyControlled"),
			Native::CallReturn<bool>(Pawn, "/Script/Engine.Pawn.IsMoveInputIgnored"),
			(int)Native::CallReturn<uint8>(Pawn, "/Script/Engine.Actor.GetLocalRole"),
			Native::IsAIController(B->Controller),
			Movement ? Movement->GetFullName() : std::string("none"), (int)Native::GetMovementMode(Pawn),
			ReadFloat(Movement, "MaxWalkSpeed"), ReadFloat(Movement, "MaxAcceleration"),
			(double)Pending.X, (double)Pending.Y, (double)Velocity.X, (double)Velocity.Y, (double)Velocity.Z);
	}

	// Called while a walking bot is trying to move: confirms the method when a bot gets somewhere, or moves on to
	// the next method when several bots have tried for a while and none has.
	inline void TrackMoveMethod(Bot* B, const FVector& Location)
	{
		if (bMoveMethodConfirmed || B->State == EBotState::Warmup) // The lobby is too short and crowded to judge by.
			return;

		float Time = Now();

		if (MoveMethodStartTime < 0.f)
			MoveMethodStartTime = Time;

		if (!B->bMoveAnchorSet)
		{
			B->MoveAnchor = Location;
			B->bMoveAnchorSet = true;
			++MoveMethodTries;
			return;
		}

		if (Dist2D(Location, B->MoveAnchor) > 400)
		{
			bMoveMethodConfirmed = true;
			LOG_INFO(LogBots, "FishBots: bots move with {}.", MoveMethodName(MoveMethod));
			return;
		}

		if (MoveMethodTries < 3 || Time - MoveMethodStartTime < 8.f || MoveMethod == EMoveMethod::Sweep)
			return;

		LogMovementDiagnostics(B);

		auto Previous = MoveMethod;
		MoveMethod = (EMoveMethod)((uint8)MoveMethod + 1);
		MoveMethodStartTime = Time;
		MoveMethodTries = 0;

		for (auto Other : AllBots)
		{
			Other->bMoveAnchorSet = false;
			Other->LastMoveToTime = -100.f;

			if (Previous == EMoveMethod::PathFollow || Previous == EMoveMethod::DirectFollow)
				Native::StopMovement(Other->Controller);
		}

		LOG_WARN(LogBots, "FishBots: no bot moved with {} in 8s, trying {}.", MoveMethodName(Previous), MoveMethodName(MoveMethod));
	}

	namespace Nav // fishbots_nav.h
	{
		inline FVector Steer(Bot* B, const FVector& Location, const FVector& Destination, float Time);
		inline bool OpenDoorAhead(Bot* B, const FVector& Direction);
		inline void WatchDoors(Bot* B);
		inline void MarkBadSpots();
		inline void Look(Bot* B, const FVector& Direction, float Time);
		inline void TakeView(Bot* B);
		inline void GiveViewBack(Bot* B);
		inline bool MustTurnFirst(Bot* B, const FVector& Direction);
		inline void LogSummary();
	}

	// Remembers a place where a bot couldn't get on, for the next matches (badspots.h). At its feet, where paths run too.
	inline void ReportBadSpot(const FVector& Location)
	{
		if (HasServerFixes())
			BadSpots::Report(FVector(Location.X, Location.Y, Location.Z - 96));
	}

	// The bot can't get where it wants: forget that chest, walk somewhere else nearby.
	inline void GiveUpOnGoal(Bot* B, const FVector& Location)
	{
		if (B->TargetContainer)
			B->SkippedContainers.push_back(B->TargetContainerIndex);

		// Not straight on, not straight back.
		B->Heading = (B->Heading < -900.f ? RandomRange(-180.f, 180.f) : B->Heading) + RandomRange(50.f, 130.f) * (RandomRange(0.f, 1.f) < 0.5f ? -1.f : 1.f);

		double Angle = B->Heading * 3.14159265358979 / 180.0, Distance = RandomRange(1200.f, 2500.f);
		B->MoveTarget = FVector(Location.X + std::cos(Angle) * Distance, Location.Y + std::sin(Angle) * Distance, Location.Z);
		B->bHasMoveTarget = true;
		B->StuckCount = 0;
		B->PathTime = -100.f;
		SetContainer(B, nullptr);
	}

	inline void MoveTowards(Bot* B, const FVector& Destination, bool bFaceMovement = true)
	{
		auto Location = B->Pawn->GetActorLocation();
		FVector Direction{ Destination.X - Location.X, Destination.Y - Location.Y, 0 };
		double Length = std::sqrt(Direction.X * Direction.X + Direction.Y * Direction.Y);

		if (Length < 1)
			return;

		bool bWalking = Native::GetMovementMode(B->Pawn) == 1;
		FVector ToGoal = Direction * (1.0 / Length);

		if (bWalking && HasServerFixes() && MoveMethod == EMoveMethod::Input)
		{
			// Around walls, not into them.
			auto Next = Nav::Steer(B, Location, Destination, Now());
			FVector ToNext{ Next.X - Location.X, Next.Y - Location.Y, 0 };
			double NextLength = std::sqrt(ToNext.X * ToNext.X + ToNext.Y * ToNext.Y);
			Direction = NextLength < 1 ? ToGoal : ToNext * (1.0 / NextLength);
		}
		else
		{
			Direction = ToGoal;
		}

		// Skydiving and falling always steer with input; the move method only matters on the ground.
		if (!bWalking || MoveMethod == EMoveMethod::Input)
		{
			if (!bWalking || !bFaceMovement || !HasServerFixes() || !Nav::MustTurnFirst(B, Direction))
				Native::AddMovementInput(B->Pawn, Direction, 1.f);
		}
		else if (MoveMethod == EMoveMethod::PathFollow || MoveMethod == EMoveMethod::DirectFollow)
		{
			float Time = Now();

			if (Time - B->LastMoveToTime > 0.5f || Dist2D(Destination, B->LastMoveToDestination) > 150)
			{
				B->LastMoveToTime = Time;
				B->LastMoveToDestination = Destination;

				uint8 Result = Native::MoveToLocation(B->Controller, Destination, MoveMethod == EMoveMethod::PathFollow);

				// No path (off the navmesh, or no navmesh at all): walk straight at it this time.
				if (Result == 0 && MoveMethod == EMoveMethod::PathFollow)
					Native::MoveToLocation(B->Controller, Destination, false);
			}
		}
		else
		{
			float Time = Now();
			float DeltaTime = (std::clamp)(Time - B->LastSweepTime, 0.f, 0.1f);
			B->LastSweepTime = Time;
			Native::SweepStep(B->Pawn, Direction * (450.0 * DeltaTime));
		}

		if (bWalking)
			TrackMoveMethod(B, Location);

		if (bFaceMovement)
		{
			if (HasServerFixes())
				Nav::Look(B, Direction, Now());
			else
				Native::SetControlRotation(B->Controller, LookAt(Location, Location + Direction));
		}

		// Stuck handling: jump first, then pick a side step. Only while the bot is really trying to get somewhere
		// (not strafing in a fight or standing at its goal), or it hops every 1.2s for no reason.
		bool bTravelling = Length > 200 && B->State != EBotState::Fighting && bWalking;

		if (!bTravelling || Dist2D(Location, B->LastPosition) > 80)
		{
			B->LastPosition = Location;
			B->LastProgressTime = Now();

			if (bTravelling)
				B->StuckCount = 0;
		}
		else if (Now() - B->LastProgressTime > 1.2f)
		{
			B->StuckCount++;
			B->LastProgressTime = Now();

			if (HasServerFixes())
			{
				B->PathTime = -100.f; // Look for another way.

				if (B->StuckCount < 3 && Nav::OpenDoorAhead(B, Direction))
					return;

				if (B->bPathEnded) // The way ends here: a door towards the goal, or it can't get in.
				{
					// On a roof or a cliff there may only be a railing or a ledge between it and the way down.
					if (B->StuckCount == 1 && !B->bLeftLandingSpot)
						Native::Jump(B->Pawn);
					else if (B->StuckCount >= 3 || !Nav::OpenDoorAhead(B, ToGoal))
						GiveUpOnGoal(B, Location);

					return;
				}
			}

			Native::Jump(B->Pawn);

			if (B->StuckCount >= 3)
			{
				// It had a route and still couldn't walk it. Without one it just ran into something.
				if (B->PathIndex < B->Path.size() && B->State != EBotState::Warmup)
					ReportBadSpot(Location);

				GiveUpOnGoal(B, Location);
			}
		}
	}

	inline void PickRoamTarget(Bot* B)
	{
		FVector Center;
		float Radius = 0;
		auto Location = B->Pawn->GetActorLocation();

		if (GetSafeZone(Center, Radius) && Dist2D(Location, Center) > Radius * 0.8f)
		{
			// Head into the next circle.
			B->MoveTarget = Center;
			B->MoveTarget.X += RandomRange(-Radius * 0.4f, Radius * 0.4f);
			B->MoveTarget.Y += RandomRange(-Radius * 0.4f, Radius * 0.4f);
		}
		else
		{
			B->MoveTarget = Location;
			B->MoveTarget.X += RandomRange(-4000.f, 4000.f);
			B->MoveTarget.Y += RandomRange(-4000.f, 4000.f);
		}

		B->bHasMoveTarget = true;
	}

	inline void StopFiring(Bot* B)
	{
		if (B->bFiring)
		{
			if (!Native::ControllerFire(B->Controller, false))
				Native::StopFire(B->Pawn);

			B->bFiring = false;
		}
	}

}

#include "fishbots_brain.h"

namespace FishBots
{
	// Players have 5 slots next to the pickaxe. Bots used to take everything they walked past, and dropped a dozen guns when
	// they died. They carry 3 guns at most, so there's room for heals. Makes room for a better gun by dropping the worst one.
	// Never two of the same: no second stack of an item, and one gun of a kind (a rarer one replaces it).
	inline bool MakeRoomFor(Bot* B, UFortItemDefinition* Def, int Count)
	{
		constexpr int MaxSlots = 5, MaxGuns = 3;

		if (!IsPrimaryQuickbar(Def))
			return true; // Ammo and materials.

		auto Info = Brain::Classify(Def);
		bool bGun = Brain::IsGun(Def);

		// Like Epic's bots, only what they can use: no fishing rods, throwables or gadgets (FISH).
		if (bGun ? !Brain::IsRealGun(Def) : Info.Heal == Brain::EHealKind::None)
			return false;

		if (Info.Rarity > B->Mind.Skill.MaxRarity) // Only strong bots get the best loot.
			return false;

		UFortItem* SameKind = nullptr;
		int Slots = 0, Guns = 0;
		UFortItem* Worst = nullptr;
		UFortItem* Spare = nullptr; // The least rare heal or throwable, given up for a first gun.
		float WorstRarity = 1e9f, SpareRarity = 1e9f;
		auto& Items = B->Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Item = Items.at(i);
			auto Other = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

			if (!Other || !IsPrimaryQuickbar(Other))
				continue;

			auto OtherInfo = Brain::Classify(Other);

			if (OtherInfo.Role == Brain::EWeaponRole::Melee) // The pickaxe has its own slot.
				continue;

			if (Other == Def)
				return !bGun && Item->GetItemEntry()->GetCount() + Count <= Def->GetMaxStackSize(); // Goes on the stack, or stays there.

			if (bGun && Brain::IsGun(Other) && OtherInfo.Role == Info.Role && Info.Role != Brain::EWeaponRole::Other)
				SameKind = Item;

			Slots++;

			if (!Brain::IsGun(Other))
			{
				if ((float)OtherInfo.Rarity < SpareRarity)
				{
					SpareRarity = (float)OtherInfo.Rarity;
					Spare = Item;
				}

				continue;
			}

			Guns++;

			// A second gun of the same kind is the first to go.
			float Worth = (float)OtherInfo.Rarity + (OtherInfo.Role == Info.Role ? 0.f : 0.5f);

			if (Worth < WorstRarity)
			{
				WorstRarity = Worth;
				Worst = Item;
			}
		}

		if (SameKind)
		{
			if (Info.Rarity <= Brain::Classify(SameKind->GetItemEntry()->GetItemDefinition()).Rarity)
				return false;

			Worst = SameKind;
		}
		else if (Slots < MaxSlots && (!bGun || Guns < MaxGuns))
			return true;
		else if (bGun && Guns == 0)
			Worst = Spare; // Any gun beats a fifth heal.
		else if ((float)Info.Rarity <= WorstRarity)
			return false;

		if (!bGun || !Worst)
			return false;

		auto Entry = Worst->GetItemEntry();
		auto Current = B->Pawn->GetCurrentWeapon();

		if (Current && Current->GetWeaponData() == Entry->GetItemDefinition())
			StopFiring(B);

		AFortPickup::SpawnPickup(Entry, B->Pawn->GetActorLocation(), EFortPickupSourceTypeFlag::GetPlayerValue(), 0, nullptr, nullptr, true);
		bool bShouldUpdate = false;
		B->Inventory->RemoveItem(Entry->GetItemGuid(), &bShouldUpdate, Entry->GetCount(), true);
		return true;
	}

	namespace NativeAI
	{
		inline void OnPawnPossessed(Bot* B);
		inline void StopBehaviorTree(Bot* B);
		inline void Watch(Bot* B, float Time);
		inline bool Drive(Bot* B, float Time, bool bThink);
		inline void Reset();
		inline void TickPending();
		inline bool HasPending();
		inline UClass* GetLivePawnClass(Bot* B);
	}

	namespace Stuck
	{
		inline bool FinishLanding(Bot* B, float Time);
		inline void Watch(Bot* B, float Time);
		inline void LoadWorldAround(Bot* B);
		inline std::string BotName(Bot* B);
	}

	namespace Mobility // fishbots_mobility.h
	{
		inline void Watch(Bot* B, float Time);
		inline bool Tick(Bot* B, float Time, bool bThink);
	}

	namespace Smash // fishbots_smash.h
	{
		inline void Watch(Bot* B, float Time);
		inline bool Tick(Bot* B, float Time, bool bThink);
	}

	// While alive, pawns spawned from Class don't make a controller of their own (the native bot pawn does, through
	// AutoPossessAI on its class default object). Their bot already has one.
	struct NoAutoPossess
	{
		UObject* Default = nullptr;
		int Offset = -1;
		uint8 Old = 0;

		NoAutoPossess(UClass* Class)
		{
			// Looked up by path each time: CreateDefaultObject caches by name and could return a freed one.
			auto Path = Class->GetPathName();
			auto Dot = Path.rfind('.');

			if (Dot == std::string::npos)
				return;

			Default = FindObject<UObject>(Path.substr(0, Dot + 1) + "Default__" + Path.substr(Dot + 1));
			Offset = Default ? Default->GetOffset("AutoPossessAI", false) : -1;

			if (Offset == -1)
				return;

			Old = Default->Get<uint8>(Offset);
			Default->Get<uint8>(Offset) = 0; // EAutoPossessAI::Disabled
		}

		~NoAutoPossess()
		{
			if (Offset != -1)
				Default->Get<uint8>(Offset) = Old;
		}
	};

	// Spawns and possesses a fresh pawn for a bot that has none (after the bus, or a lost pawn), with its skin.
	inline AFortPlayerPawnAthena* SpawnPawnFor(Bot* B, const FVector& Location)
	{
		auto PawnClass = B->PawnClass ? NativeAI::GetLivePawnClass(B) : nullptr;

		if (!PawnClass)
			PawnClass = GetPawnClass();

		if (!PawnClass || !B->Controller)
			return nullptr;

		FTransform SpawnTransform{};
		SpawnTransform.Translation = Location;
		SpawnTransform.Scale3D = FVector(1, 1, 1);

		AFortPlayerPawnAthena* Pawn = nullptr;

		{
			NoAutoPossess Guard(PawnClass);
			Pawn = GetWorld()->SpawnActor<AFortPlayerPawnAthena>(PawnClass, SpawnTransform, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
		}

		if (!Pawn)
			return nullptr;

		static int PawnControllerOffset = Pawn->GetOffset("Controller", false);
		AActor* AutoController = PawnControllerOffset != -1 ? Pawn->Get<AActor*>(PawnControllerOffset) : nullptr;

		B->Controller->Possess(Pawn);

		if (AutoController && AutoController != B->Controller)
			AutoController->K2_DestroyActor();

		SetBotPawn(B, Pawn);
		LinkPlayerAttributes(Pawn);
		Pawn->SetMaxHealth(100);
		Pawn->SetHealth(100);

		static int HeroTypeOffset = B->PlayerState ? B->PlayerState->GetOffset("HeroType", false) : -1;

		if (HeroTypeOffset != -1)
		{
			if (auto HeroType = B->PlayerState->Get<UFortItemDefinition*>(HeroTypeOffset))
				ApplyHID(Pawn, HeroType, true);
		}

		B->Mind.bAimInitialised = false;
		B->Mind.LastHealthAndShield = Brain::HealthAndShield(Pawn);
		SetHealingItem(B, nullptr);
		B->bFiring = false;
		B->bMoveAnchorSet = false;
		B->LastPosition = Location;
		B->LastProgressTime = Now();
		B->FallingSince = -1.f;
		B->Mind.NextWeaponSwapTime = 0.f;
		Brain::EquipForRange(B, -1, Now());

		// A new pawn stops the controller's behaviour tree; start it again for native bots.
		if (B->bNative)
			NativeAI::OnPawnPossessed(B);

		return Pawn;
	}

	// The pawn was destroyed without the bot dying (health above 0): a level unload, a phase change or the world's
	// kill-Z took it. Give the bot a fresh pawn instead of counting an elimination. Returns false when that fails or
	// keeps happening, and the bot is eliminated after all.
	inline bool ReplaceLostPawn(Bot* B, const char* Reason)
	{
		if (!B->Controller || ++B->PawnLossCount > 3)
			return false;

		auto PawnClass = GetPawnClass();

		if (!PawnClass)
			return false;

		FVector Location = B->LastKnownLocation;

		if (B->State == EBotState::InBus)
		{
			if (auto Aircraft = GetAircraft())
			{
				Location = Aircraft->GetActorLocation();
				Location.Z -= 1000;
			}
		}
		else
		{
			Location.Z += 300; // Fell through the world: put it back a little higher.
		}

		auto Pawn = SpawnPawnFor(B, Location);

		if (!Pawn)
			return false;

		if (B->State == EBotState::InBus)
		{
			Pawn->SetCanBeDamaged(false);
			Native::SetHidden(Pawn, true);
		}

		LOG_WARN(LogBots, "FishBots: {} lost its pawn ({}, state {}, at {:.0f} {:.0f} {:.0f}); gave it a new one ({} of 3).",
			B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", Reason, StateName(B->State),
			(double)Location.X, (double)Location.Y, (double)Location.Z, B->PawnLossCount);
		return true;
	}

	inline void ReportDeath(Bot* B, AFortPlayerStateAthena* KillerState, AFortPawn* KillerPawn); // fishbots_deaths.h

	inline void OnBotDied(Bot* B)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		B->State = EBotState::Dead;
		SetTarget(B, nullptr);

		// Kill credit for whoever hit the bot last.
		AFortPlayerStateAthena* KillerPlayerState = nullptr;
		AFortPawn* KillerPawn = nullptr;

		if (B->Pawn)
		{
			auto KillerController = bHitsKnown ? nullptr : (AController*)Native::GetLastHitBy(B->Pawn);

			if (KillerController && KillerController->IsValidLowLevel())
			{
				KillerPlayerState = Cast<AFortPlayerStateAthena>(KillerController->GetPlayerState());
				KillerPawn = Cast<AFortPawn>(KillerController->GetPawn());
			}
		}

		// 26.x damage goes through the ability system and leaves LastHitBy empty: ask the brain who it was.
		if (!KillerPlayerState)
		{
			if (auto Guessed = Brain::ResolveKiller(B, Now()))
			{
				KillerPawn = Guessed;

				if (auto KillerController = (AController*)Guessed->GetController(); KillerController && KillerController->IsValidLowLevel())
					KillerPlayerState = Cast<AFortPlayerStateAthena>(KillerController->GetPlayerState());
			}
		}

		// The shooter may have died in the meantime and have no controller or pawn left: its player state is still there.
		if (!KillerPlayerState && Brain::WasHitLately(B, Now()) && IsLive(B->LastHitState, B->LastHitStateIndex))
			KillerPlayerState = B->LastHitState;

		if (KillerPlayerState && KillerPlayerState != B->PlayerState)
		{
			if (MemberOffsets::FortPlayerStateAthena::KillScore != -1 && MemberOffsets::FortPlayerStateAthena::KillScore != 0)
				KillerPlayerState->Get<int>(MemberOffsets::FortPlayerStateAthena::KillScore)++;

			if (MemberOffsets::FortPlayerStateAthena::TeamKillScore != -1 && MemberOffsets::FortPlayerStateAthena::TeamKillScore != 0)
				KillerPlayerState->Get<int>(MemberOffsets::FortPlayerStateAthena::TeamKillScore)++;

			KillerPlayerState->ClientReportKill(B->PlayerState);
		}

		// Drop the bot's loot where it died.
		if (B->Inventory && B->Pawn)
		{
			auto DeathLocation = B->Pawn->GetActorLocation();
			auto& Items = B->Inventory->GetItemList().GetItemInstances();

			for (int i = 0; i < Items.Num(); ++i)
			{
				auto Item = Items.at(i);

				if (!Item)
					continue;

				auto Def = Item->GetItemEntry()->GetItemDefinition();

				if (!Def || Def->GetPathName().find("Pickaxe") != std::string::npos || Def->GetPathName().find("BuildingItemData") != std::string::npos || Def->GetPathName().find("EditTool") != std::string::npos)
					continue;

				AFortPickup::SpawnPickup(Item->GetItemEntry(), DeathLocation, EFortPickupSourceTypeFlag::GetPlayerValue(), EFortPickupSpawnSource::GetPlayerEliminationValue(), nullptr, nullptr, true);
			}
		}

		// Take the bot out of the alive lists. The native elimination path does this for Epic's own bots, so only
		// do it ourselves when the bot is still listed.
		bool bWasListed = false;

		if (auto AliveBots = GetAliveBotsArray())
		{
			for (int i = 0; i < AliveBots->Num(); ++i)
			{
				if (AliveBots->at(i) == B->Controller)
				{
					AliveBots->at(i) = AliveBots->at(AliveBots->Num() - 1); // RemoveAt only drops the last entry.
					AliveBots->RemoveAt(AliveBots->Num() - 1, 1);
					bWasListed = true;
					break;
				}
			}
		}

		if (bWasListed || !GetAliveBotsArray())
		{
			if (B->bInPlayersLeft && GameState->GetPlayersLeft() > 0)
				--GameState->GetPlayersLeft();

			GameState->OnRep_PlayersLeft();
			AdjustBotCounters(GameState, -1);
		}

		LOG_INFO(LogBots, "FishBots: {} was eliminated{}.", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot",
			KillerPlayerState ? " by " + KillerPlayerState->GetPlayerName().ToString() : "");

		ReportDeath(B, KillerPlayerState, KillerPawn); // Last: if this crashes, the rest is done.
	}

	// Puts a bot on the bus the way players board it: no pawn while riding, bInAircraft set. On 26.x a pawn left
	// under the bus was killed the moment the Aircraft phase began (all 49 bots "health 0" in one second), and before
	// that, fell into the kill floor. The pawn comes back when the bot jumps (ThinkBus).
	// Bots walk around in the lobby, with short stops and a jump now and then. Where Fortnite's own AI walks its bots there,
	// it keeps doing that.
	inline void TickLobby(Bot* B, float Time, bool bThink)
	{
		if (Native::GetMovementMode(B->Pawn) != 1)
			return;

		auto Location = B->Pawn->GetActorLocation();

		if (B->LobbySince < 0.f || B->LobbySince > Time)
		{
			B->LobbySince = Time;
			B->LobbyHome = Location;
			B->LobbyPauseUntil = Time + RandomRange(0.5f, 4.f);
			B->bLobbyOurs = !B->bNative;
			B->bHasMoveTarget = false;
			return;
		}

		if (!B->bLobbyOurs)
		{
			if (Dist2D(Location, B->LobbyHome) > 300) // Its own AI walks it. Look again in a while.
			{
				B->LobbyHome = Location;
				B->LobbySince = Time;
			}
			else if (Time - B->LobbySince > 6.f)
			{
				static int Logged = 0;
				B->bLobbyOurs = true;

				if (Logged++ < 5)
					LOG_INFO(LogBots, "FishBots: Fortnite's AI doesn't walk {} in the lobby, our brain does.", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot");
			}

			return;
		}

		if (bThink && std::rand() % 40 == 0)
			Native::Jump(B->Pawn);

		if (Time < B->LobbyPauseUntil)
			return;

		if (B->bHasMoveTarget && (Dist2D(Location, B->MoveTarget) < 150 || Time - B->LobbyGoalTime > 10.f))
		{
			B->bHasMoveTarget = false;
			B->LobbyPauseUntil = Time + RandomRange(1.f, 6.f);
			return;
		}

		if (!B->bHasMoveTarget)
		{
			double Angle = RandomRange(-180.f, 180.f) * 3.14159265358979 / 180.0, Distance = RandomRange(600.f, 2000.f);
			B->MoveTarget = FVector(B->LobbyHome.X + std::cos(Angle) * Distance, B->LobbyHome.Y + std::sin(Angle) * Distance, Location.Z);
			B->bHasMoveTarget = true;
			B->LobbyGoalTime = Time;
			B->LastPosition = Location;
			B->LastProgressTime = Time;
			B->StuckCount = 0;
		}

		MoveTowards(B, B->MoveTarget);
	}

	inline void LeaveLobby(Bot* B)
	{
		if (B->bLobbyOurs)
			Nav::GiveViewBack(B);

		B->bHasMoveTarget = B->bLobbyOurs = false;
		B->LobbySince = -1.f;
	}

	inline void BoardBus(Bot* B)
	{
		LeaveLobby(B);

		if (B->Pawn)
		{
			StopFiring(B);

			if (B->Controller)
				B->Controller->UnPossess();

			B->Pawn->K2_DestroyActor();
			SetBotPawn(B, nullptr);
		}

		SetBotInAircraft(B, true);
		B->State = EBotState::InBus;
		B->JumpTime = 0.f;
		B->bDropPicked = B->bFromBus = B->bSkydiveChecked = false;
		B->FollowIndex = -1;
		SetTarget(B, nullptr);
	}

	namespace Drop // fishbots_drop.h
	{
		inline void GiveUp();
		inline bool IsDone();
		inline void Tick(EAthenaGamePhase Phase, float Time);
		inline bool Pick(Bot* B, const std::vector<FVector>& HumanSpots);
		inline float PickJumpTime(Bot* B);
		inline void SendFollowers(float Time);
		inline void LogPositions(float Time);
		inline void Follow(Bot* B, float Time);
		inline void Reset();
	}

	// The same flag a player sets with the emote key. Every client writes the line in the feed by itself.
	inline void ThankBusDriver(Bot* B)
	{
		static int Offset = B->PlayerState->GetOffset("bThankedBusDriver", false);

		if (Offset == -1)
			return;

		static auto Mask = GetFieldMask(B->PlayerState->GetProperty("bThankedBusDriver", false));
		B->PlayerState->SetBitfieldValue(Offset, Mask, true);
		B->PlayerState->ForceNetUpdate();

		static int Logged = 0;

		if (Logged++ < 40)
			LOG_INFO(LogBots, "FishBots: {} thanks the bus driver.", Stuck::BotName(B));
	}

	// How the bot comes down: most fall for as long as they can, like players in a hurry, the rest open their glider early.
	inline void PlanDive(Bot* B)
	{
		bool bDives = RandomRange(0.f, 1.f) < 0.8f;
		B->GliderHeight = bDives ? RandomRange(8000.f, 12000.f) : RandomRange(15000.f, 30000.f);
		B->GliderTryTime = 0.f;
		B->bGliderOpen = false;

		// Fortnite's AI opens the glider the moment it runs. It's back after the landing (NativeAI::Drive).
		if (B->bNative)
		{
			NativeAI::StopBehaviorTree(B);
			B->bTreePaused = true;
		}
	}

	inline void ThinkBus(Bot* B, float Time)
	{
		auto Aircraft = GetAircraft();

		if (!Aircraft)
			return;

		if (B->JumpTime == 0.f)
		{
			// Pick when and where it drops; a bot that still has a pawn rides hidden.
			B->JumpTime = Time + RandomRange(5.f, 35.f);
			B->DropLocation = Brain::PickDropSpot(B, CachedDropSpots, Aircraft->GetActorLocation());

			// 26.x: choose the place now and jump where the bus comes closest to it, like players do.
			if (HasServerFixes() && BusPath.bValid && Drop::Pick(B, {}))
			{
				B->bDropPicked = true;
				B->JumpTime = Drop::PickJumpTime(B);
			}

			// About one in three says thanks, some time before it jumps.
			B->ThankTime = HasServerFixes() && B->PlayerState && RandomRange(0.f, 1.f) < 0.35f ? RandomRange(Time + 1.f, (std::max)(Time + 2.f, B->JumpTime - 0.5f)) : -1.f;

			if (B->Pawn)
			{
				B->Pawn->SetCanBeDamaged(false);
				Native::SetHidden(B->Pawn, true);
			}

			return;
		}

		if (B->ThankTime >= 0.f && Time >= B->ThankTime)
		{
			B->ThankTime = -1.f;
			ThankBusDriver(B);
		}

		if (Time < B->JumpTime && !B->Pawn)
			return;

		if (Time < B->JumpTime)
		{
			// Ride along with the bus, so the bot isn't left on (and lost with) the warmup island.
			FVector Riding = Aircraft->GetActorLocation();
			Riding.Z -= 1000;
			B->Pawn->TeleportTo(Riding, FRotator());
			return;
		}

		if (HasServerFixes())
		{
			// World partition: only cells near players exist on the server, and the warmup island's chests are gone
			// after the bus starts. Bots drop where the scouts found chests (fishbots_drop.h), or else once a player has
			// jumped, at chests that are loaded around them. One at a time and not on top of anyone: all 49 used to land
			// beside the first player in 2 seconds.
			static float NextDropTime = 0.f;

			if (NextDropTime > Time + 5.f)
				NextDropTime = 0.f; // The clock restarted with a new match.

			if (Time < NextDropTime)
				return;

			std::vector<FVector> HumanSpots;  // Everyone off the bus, still in the air or not.
			std::vector<FVector> LandedSpots;
			auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
			auto& AlivePlayers = GameMode->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				if (auto PC = AlivePlayers.at(i); PC && PC->GetPawn())
				{
					auto Mode = Native::GetMovementMode(Cast<AFortPlayerPawn>(PC->GetPawn()));

					HumanSpots.push_back(PC->GetPawn()->GetActorLocation());

					if (Mode == 1 /* walking */)
						LandedSpots.push_back(PC->GetPawn()->GetActorLocation());
				}
			}

			// All over the island where the scouts looked, else at chests that are loaded around the players.
			if (!B->bDropPicked && !Drop::Pick(B, HumanSpots))
			{
				static float NextDropSpotRefresh = 0.f;

				if (NextDropSpotRefresh > Time + 5.f)
					NextDropSpotRefresh = 0.f;

				if (Time >= NextDropSpotRefresh)
				{
					NextDropSpotRefresh = Time + 3.f;
					CacheDropSpots();
				}

				std::vector<FVector> Good;

				for (auto& Spot : CachedDropSpots)
				{
					double Nearest = 1e18;

					for (auto& Human : HumanSpots)
						Nearest = (std::min)(Nearest, Dist2D(Spot, Human));

					if (Nearest > 5000 && Nearest < 30000)
						Good.push_back(Spot);
				}

				if (!Good.empty())
				{
					// The least crowded of a few random chests.
					int BestCrowd = INT_MAX;

					for (int Try = 0; Try < 6; ++Try)
					{
						auto& Candidate = Good.at(std::rand() % Good.size());
						int Crowd = 0;

						for (auto Other : AllBots)
						{
							if (Other != B && Other->IsAlive() && Other->State != EBotState::InBus && Dist2D(Other->DropLocation, Candidate) < 3000)
								++Crowd;
						}

						if (Crowd < BestCrowd)
						{
							BestCrowd = Crowd;
							B->DropLocation = Candidate;
						}
					}
				}
				else if (!LandedSpots.empty())
				{
					// No chests loaded: somewhere in a ring around a player, 60 to 150 m away.
					double Angle = RandomRange(0.f, 6.2831853f), Distance = RandomRange(6000.f, 15000.f);
					B->DropLocation = LandedSpots.at(std::rand() % LandedSpots.size());
					B->DropLocation.X += Distance * std::cos(Angle);
					B->DropLocation.Y += Distance * std::sin(Angle);
				}
				else
				{
					B->JumpTime = Time + 2.f; // Nobody has jumped yet; keep riding.
					return;
				}
			}

			NextDropTime = Time + (B->bDropPicked ? RandomRange(0.15f, 0.4f) : RandomRange(0.4f, 1.f));
			B->bFromBus = B->bDropPicked && Time < BusPath.DropEnd + 5.f; // Later than that the bus is off the island.
		}

		FVector Above = B->DropLocation;
		// 26.x: start near the ground; the skydive below lifts the bot from there. If it doesn't work, it's safe anyway.
		Above.Z += HasServerFixes() ? 150 : 2500;

		if (B->bFromBus)
		{
			Above = Aircraft->GetActorLocation();
			Above.X += RandomRange(-300.f, 300.f);
			Above.Y += RandomRange(-300.f, 300.f);
			Above.Z -= 500;
		}

		// Riding without a pawn: give it one at the drop spot.
		if (!B->Pawn)
		{
			if (!SpawnPawnFor(B, Above))
			{
				B->JumpTime = Time + 2.f;
				return;
			}

			SetBotInAircraft(B, false);
		}

		Native::SetHidden(B->Pawn, false);
		B->Pawn->TeleportTo(Above, FRotator());

		// From the bus the map is only loaded once it gets low (ThinkSkydive), or every bot would drag a loaded area
		// across the whole island.
		if (B->bFromBus)
			Native::SetAlwaysRelevant(B->Pawn, true); // Until it lands, so players see it leave the bus and glide.
		else
			Stuck::LoadWorldAround(B);

		// The safety net's last ground is still the warmup island; use the drop spot from here on.
		B->LastGroundLocation = B->DropLocation;
		B->bHasGroundLocation = true;

		// No damage until it lands (ThinkSkydive): bots without a working glider would die from the fall.
		B->Pawn->SetCanBeDamaged(false);

		if (!Native::StartSkydive(B->Pawn, HasServerFixes() ? 8000.f : 12000.f))
			LOG_WARN(LogBots, "FishBots: no skydive function on this build, the bot will fall instead.");

		if (B->bFromBus)
		{
			static int Logged = 0;
			B->Pawn->TeleportTo(Above, FRotator()); // The skydive above starts at a height over the ground: back to the bus.
			B->bSkydiveChecked = false;
			PlanDive(B);

			if (Logged++ < 60)
				LOG_INFO(LogBots, "FishBots: {} jumps out of the bus at {:.0f} {:.0f} {:.0f}, {:.0f} from its drop spot{}.", Stuck::BotName(B), (double)Above.X, (double)Above.Y,
					(double)Above.Z, Dist2D(Above, B->DropLocation), B->FollowIndex != -1 ? " (near a player)" : "");
		}

		B->SkydiveStartTime = Time;
		B->State = EBotState::Skydiving;
	}

	// The long way down from the bus: fall and then glide to the drop spot, fast enough to be there when it reaches the ground.
	inline void GlideFromBus(Bot* B, float Time, uint8 Mode)
	{
		auto Location = B->Pawn->GetActorLocation();
		double Height = Location.Z - B->DropLocation.Z;

		if (Height > 10000)
			Drop::Follow(B, Time);

		if (Height < 20000) // It falls 5000 a second, and the ground has to be there in time.
			Stuck::LoadWorldAround(B);

		if (!B->bSkydiveChecked && Time - B->SkydiveStartTime > 1.f)
		{
			static int Logged = 0;
			B->bSkydiveChecked = true;
			bool bAgain = Mode != 6 && Mode != 1 && Native::BeginSkydiving(B->Pawn);

			if (bAgain || Logged < 5)
				LOG_INFO(LogBots, "FishBots: {} 1s after its jump: movement mode {}, height {:.0f}{}.", Stuck::BotName(B), (int)Mode, Height, bAgain ? ", started skydiving again" : "");

			Logged++;
		}

		auto Velocity = Mode == 1 ? nullptr : Native::GetVelocityPtr(B->Pawn);

		if (!Velocity)
			return;

		constexpr double MaxGlideSpeed = 3000, FallSpeed = 5000, GlideFallSpeed = 500;
		double DX = B->DropLocation.X - Location.X, DY = B->DropLocation.Y - Location.Y;
		double Distance = std::sqrt(DX * DX + DY * DY);
		uint8 Custom = Native::GetCustomMode(B->Pawn);

		// Open the glider at the height it picked, or earlier when it would only just get there from here.
		if (Custom == Native::Freefall && Time >= B->GliderTryTime && Time - B->SkydiveStartTime > 0.5f
			&& (Height <= B->GliderHeight || Height * MaxGlideSpeed / GlideFallSpeed * 0.9 <= Distance))
		{
			B->GliderTryTime = Time + 1.f;
			bool bFound = Native::OpenGlider(B->Pawn);
			Custom = Native::GetCustomMode(B->Pawn);
			static int Failed = 0;

			if (Custom != Native::Gliding && Failed++ < 20)
				LOG_WARN(LogBots, "FishBots: {}'s glider didn't open at height {:.0f} (function {}, custom mode {}).", Stuck::BotName(B), Height, bFound ? "called" : "not found", (int)Custom);
		}

		if (Custom == Native::Gliding && !B->bGliderOpen)
		{
			static int Logged = 0;
			B->bGliderOpen = true;

			if (Logged++ < 60)
				LOG_INFO(LogBots, "FishBots: {}'s glider opened after {:.1f}s of falling, at height {:.0f} (planned {:.0f}), {:.0f} from its drop spot.", Stuck::BotName(B),
					Time - B->SkydiveStartTime, Height, B->GliderHeight, Distance);
		}

		double TimeLeft = (std::max)(Height, 300.0) / (std::max)(-(double)Velocity->Z, 600.0);

		if (Custom == Native::Freefall) // Most of the time left is under the glider.
			TimeLeft = (std::max)(Height - B->GliderHeight, 0.0) / FallSpeed + (std::min)((std::max)(Height, 300.0), B->GliderHeight) / GlideFallSpeed;

		double Speed = Distance < 200 ? 0 : (std::min)(Distance / TimeLeft, MaxGlideSpeed);

		Velocity->X = Distance < 1 ? 0 : DX / Distance * Speed;
		Velocity->Y = Distance < 1 ? 0 : DY / Distance * Speed;

		if (Distance > 200)
			Native::SetControlRotation(B->Controller, LookAt(Location, FVector(B->DropLocation.X, B->DropLocation.Y, Location.Z)));
	}

	inline void ThinkSkydive(Bot* B, float Time)
	{
		uint8 Mode = Native::GetMovementMode(B->Pawn);

		if (Time - B->SkydiveStartTime > 5.f && Stuck::FinishLanding(B, Time))
			return; // On the ground within a few frames.

		if (B->bFromBus)
			GlideFromBus(B, Time, Mode);

		// Glide gently towards the drop spot (native bots steer themselves).
		if (!B->bNative && !B->bFromBus)
			MoveTowards(B, B->DropLocation);

		// 26.x: a fresh pawn can still say "walking" before the skydive has started.
		if (HasServerFixes() && Time - B->SkydiveStartTime < 1.f)
			return;

		// 26.x: a bot still in the air after 45s (110 from the bus) isn't coming down by itself; set it down at its drop
		// spot. The same for one that sank through ground that wasn't loaded.
		bool bUnderGround = B->bFromBus && Mode != 1 && B->Pawn->GetActorLocation().Z < B->DropLocation.Z - 3000;

		if (HasServerFixes() && Mode != 1 && (bUnderGround || Time - B->SkydiveStartTime > (B->bFromBus ? 110.f : 45.f)))
		{
			FVector Ground = B->DropLocation;
			Ground.Z += 150;
			B->Pawn->TeleportTo(Ground, FRotator());
			LOG_WARN(LogBots, "FishBots: {} was {} after {:.0f}s (movement mode {}), set down at its drop spot.",
				B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", bUnderGround ? "under the ground" : "still in the air", Time - B->SkydiveStartTime, (int)Mode);
			Mode = 1;
		}

		if (Mode == 1 /* walking */ || Time - B->SkydiveStartTime > (B->bFromBus ? 130.f : 90.f))
		{
			static int Landings = 0;

			if (HasServerFixes() && Landings++ < 60)
				LOG_INFO(LogBots, "FishBots: {} landed {:.0f}s after its drop, {:.0f} from its drop spot.",
					B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", Time - B->SkydiveStartTime,
					Dist2D(B->Pawn->GetActorLocation(), B->DropLocation));

			if (B->bFromBus)
			{
				B->bFromBus = false;
				Native::SetAlwaysRelevant(B->Pawn, false);
				Stuck::LoadWorldAround(B);
			}

			B->LandedTime = Time;
			B->StuckSince = B->AreaSince = -1.f;
			B->PutBacks = 0;
			B->bLeftLandingSpot = false;
			B->NativeStartTime = Time; // NativeAI::Watch measures walking, not the glide.
			B->NativeStartLocation = B->Pawn->GetActorLocation();
			B->Pawn->SetCanBeDamaged(true);
			B->State = EBotState::Looting;
			B->LootingGiveUpTime = Time + B->Mind.Skill.LootTime;

			EquipBestWeapon(B); // Its pickaxe, until it finds a gun.

			static int Logged = 0;
			LogBotState(B, "landed", Logged);
		}
	}

	// Aim, weapon choice, fight movement and building live in the brain (fishbots_brain.h).
	inline void ThinkCombat(Bot* B, float Time)
	{
		Brain::ThinkCombat(B, Time);
	}

	inline void ThinkGround(Bot* B, float Time)
	{
		// Fights, healing, reacting to being shot and chasing remembered enemies come first (fishbots_brain.h).
		if (Brain::ThinkGround(B, Time))
			return;

		// In the storm nothing else matters: unarmed bots used to keep looting there.
		if (IsInStorm(B->Pawn->GetActorLocation()) && (B->State == EBotState::Looting || !B->bHasMoveTarget))
		{
			B->State = EBotState::Roaming;
			SetContainer(B, nullptr);
			Brain::PickRoamTarget(B); // Heads into the next circle.
		}

		if (B->State == EBotState::Looting)
		{
			if (!B->TargetContainer || B->TargetContainer->IsAlreadySearched())
				SetContainer(B, FindNearestContainer(B, B->Mind.Skill.LootRadius));

			if (!B->TargetContainer || Time > B->LootingGiveUpTime)
			{
				if (B->TargetContainer) // Couldn't get there in time. Else an unarmed bot walks back to it again and again.
				{
					B->SkippedContainers.push_back(B->TargetContainerIndex);
					SetContainer(B, nullptr);
				}

				B->State = EBotState::Roaming;

				// Without somewhere to go, a bot with no gun is sent back to looting next time: on a roof with no chest it stood
				// there until the stuck fix moved it.
				if (!B->bHasMoveTarget)
					Brain::PickRoamTarget(B);

				return;
			}

			auto ContainerLocation = B->TargetContainer->GetActorLocation();

			if (Dist3D(ContainerLocation, B->Pawn->GetActorLocation()) < 250)
			{
				B->TargetContainer->SpawnLoot(B->Pawn);
				B->TargetContainer->SetAlreadySearched(true);
				SetContainer(B, nullptr);
			}
			else
			{
				MoveTowards(B, ContainerLocation);
			}

			return;
		}

		// Roaming: walk somewhere, heading into the storm circle when outside it.
		if (!B->bHasMoveTarget || Dist2D(B->Pawn->GetActorLocation(), B->MoveTarget) < 300)
		{
			// Unarmed bots go looting again.
			if (!B->bHasWeapon)
			{
				B->State = EBotState::Looting;
				B->LootingGiveUpTime = Time + B->Mind.Skill.LootTime * 0.75f;
				B->bHasMoveTarget = false;
				return;
			}

			Brain::PickRoamTarget(B);
		}

		MoveTowards(B, B->MoveTarget);
	}

	inline int HumansInMatch()
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		return GameMode->GetAlivePlayers().Num();
	}

	inline int BotsNeededToFill()
	{
		return (std::max)(0, (std::min)(TargetPlayerCount - HumansInMatch() - CountAliveBots(), MaxBots - (int)AllBots.size()));
	}

	// Moves the warmup countdown so the timer players see ends when the bus will actually start.
	inline void SetWarmupCountdownEnd(float EndTime)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		float Time = Now();

		if (!GameMode || !GameState)
			return;

		Warmup::Set(GameMode, GameState, Time, EndTime, EndTime - Time, EndTime - Time);
	}

	// Starts the fill schedule (called when the first player is in warmup, or by "cheat bots fill" with no delay).
	inline void ScheduleFill(bool bImmediate = false)
	{
		if (HumansInMatch() == 0 && !TestMode::IsOn())
			return;

		bFillScheduled = true;
		bFilledThisMatch = true;
		FillStartTime = Now() + (bImmediate ? 0.f : RandomRange(FillDelayMin, (std::max)(FillDelayMin, FillDelayMax)));
		LobbyRest = 3.f;

		// A test match waits for the scouts (about 70 s, the server stands still a lot meanwhile), and gives the bots time to walk about.
		if (TestMode::IsOn())
		{
			FillStartTime = Now() + 75.f;
			LobbyRest = 20.f;
		}

		FillTotal = 0; // Worked out when the fill starts, so it counts everyone who joined during the delay.
		FillSpawned = 0;

		if (bStartMatchAfterFill)
			SetWarmupCountdownEnd(FillStartTime + GetFillTime() + LobbyRest);

		LOG_INFO(LogBots, "FishBots: lobby fill starts in {:.0f}s and lasts {:.0f}s.", FillStartTime - Now(), GetFillTime());
	}

	inline void TickFill()
	{
		if (!bFillScheduled)
			return;

		float Time = Now();

		if (Time < FillStartTime)
			return;

		if (FillTotal == 0 && FillSpawned == 0)
		{
			FillTotal = BotsNeededToFill();
			LOG_INFO(LogBots, "FishBots: filling the lobby with {} bots ({} humans).", FillTotal, HumansInMatch());
		}

		float Progress = FillDuration <= 0.f ? 1.f : (std::min)(1.f, (Time - FillStartTime) / GetFillTime());
		int ShouldHave = (int)std::ceil(Progress * FillTotal);

		while (FillSpawned < ShouldHave)
		{
			FillSpawned++; // Count failures too, so a bad spawn can't stall the fill.
			SpawnBots(1);
		}

		if (Progress >= 1.f && !NativeAI::HasPending() && (!TestMode::IsOn() || Time >= FillStartTime + GetFillTime() + LobbyRest)) // The game's AI spawner may still owe us some bots.
		{
			bFillScheduled = false;
			LOG_INFO(LogBots, "FishBots: lobby fill done ({} bots alive).", CountAliveBots());

			if (bStartMatchAfterFill)
				bStartMatchRequested = true;
		}
	}

	// Kept for the "cheat bots fill" command: fill now, spread over FillDuration.
	inline void FillLobby()
	{
		ScheduleFill(true);
	}

	// True once, when the fill is done and the match should start. The server tick starts the bus.
	inline bool ConsumeStartMatchRequest()
	{
		bool bRequested = bStartMatchRequested;
		bStartMatchRequested = false;
		return bRequested;
	}

	inline void Reset();
	inline void TickSpectatorHealth(EAthenaGamePhase Phase, float Time); // fishbots_health.h

	inline void Tick()
	{
		if (!bEnabled || bGameRunsBots || !IsAvailable())
			return;

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (NextCountsLogTime >= 0.f && GameState && Now() >= NextCountsLogTime)
		{
			NextCountsLogTime = -1.f;
			LogCounts("2s after the death");
		}

		if (!GameState)
			return;

		auto Phase = GameState->GetGamePhase();

		if (bFillLobby && !bFilledThisMatch && Phase == EAthenaGamePhase::Warmup)
			ScheduleFill();

		if (Phase == EAthenaGamePhase::Warmup)
			TickFill();
		else
			bFillScheduled = false;

		{
			auto Scout = [&]() { Drop::Tick(Phase, Now()); };
			void* Address = nullptr;

			if (!RunGuarded([](void* Context) { (*(decltype(Scout)*)Context)(); }, &Scout, &Address))
			{
				Drop::GiveUp();
				LOG_ERROR(LogBots, "FishBots: caught a crash while scouting at 0x{:x} (exe+0x{:x}), bots land near players instead.", __int64(Address),
					__int64(Address) - __int64(GetModuleHandleW(0)));
			}
		}

		NativeAI::TickPending(); // Bots the game's own AI spawner made (fishbots_native.h).

		if (AllBots.empty())
			return;

		// Session restart (ReturnToMainMenu on the last player): the GC frees the bots' actors while we still hold
		// them. If the world or any living bot's controller is gone, forget every bot; their objects are gone too.
		bool bStale = BotsWorld && (GetWorld() != BotsWorld || !IsLive(BotsWorld, BotsWorldIndex));

		for (auto B : AllBots)
		{
			if (B->IsAlive() && B->Controller && !IsLive(B->Controller, B->ControllerIndex))
				bStale = true;
		}

		if (bStale)
		{
			LOG_INFO(LogBots, "FishBots: the session restarted, forgetting {} bots.", AllBots.size());
			Reset();
			return;
		}

		// A pawn the GC already freed is the same as no pawn (lost-pawn recovery takes it from there), and any other
		// object a bot kept (target, chest, item) is dropped once freed.
		for (auto B : AllBots)
		{
			if (B->Pawn && !IsLive(B->Pawn, B->PawnIndex))
				SetBotPawn(B, nullptr);

			ForgetFreedRefs(B);
		}

		if (Phase >= EAthenaGamePhase::Aircraft && CachedDropSpots.empty() && !HasServerFixes()) // 26.x refreshes on its own every 3s
			CacheDropSpots();

		float Time = Now();
		TickSpectatorHealth(Phase, Time);
		Drop::SendFollowers(Time);
		Blasts::Tick(Time);
		Shots28::Tick();
		Drop::LogPositions(Time);

		for (auto B : AllBots)
		{
			auto Think = [&]()
			{
				if (!B->IsAlive())
					return;

				if (B->Controller && B->PlayerState)
					Ids::ShowName(B->PlayerState);

				// On the bus with no pawn (boarded like a player): nothing to check until it jumps.
				if (B->State == EBotState::InBus && !B->Pawn && B->Controller)
				{
					ThinkBus(B, Time);
					return;
				}

				if (B->Pawn && !B->Pawn->IsActorBeingDestroyed())
					Blasts::Watch(B, Time);

				if (!B->Pawn || !B->Controller || B->Pawn->IsActorBeingDestroyed() || B->Pawn->GetHealth() <= 0)
				{
					// Say why, so a mass elimination in the log shows its cause.
					const char* Reason = !B->Controller ? "controller gone" : !B->Pawn ? "pawn gone" : B->Pawn->IsActorBeingDestroyed() ? "pawn destroyed" : "health 0";
					float Health = B->Pawn ? B->Pawn->GetHealth() : -1.f; // Still readable while the actor is being destroyed.

					// Destroyed with health left is not a death (phase change, level unload, kill-Z), except for the last bit
					// of health in the storm: the storm kills without bringing it to 0.
					bool bStormDeath = Health >= 0.f && Health <= 15.f && IsInStorm(B->LastKnownLocation);

					if (B->Controller && !bStormDeath && (!B->Pawn || (B->Pawn->IsActorBeingDestroyed() && Health > 0)) && ReplaceLostPawn(B, Reason))
						return;

					// The hit's cue can arrive just after the health drop: give a one-shot kill a moment to name the shooter.
					if (bHitsKnown && B->Controller && B->Pawn && Time - B->LastHitTime > 1.5f)
					{
						if (B->DeathSeenTime < 0.f)
							B->DeathSeenTime = Time;

						if (Time - B->DeathSeenTime < 0.3f)
							return;
					}

					LOG_INFO(LogBots, "FishBots: {} died: {} (state {}, health {:.0f}, last at {:.0f} {:.0f} {:.0f}).",
						B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", Reason, StateName(B->State), Health,
						(double)B->LastKnownLocation.X, (double)B->LastKnownLocation.Y, (double)B->LastKnownLocation.Z);

					OnBotDied(B);
					return;
				}

				B->LastKnownLocation = B->Pawn->GetActorLocation();

				// Safety net: a bot that keeps falling (off the map, or dropped with no glider) is put back on the ground
				// before it reaches the kill floor. Riding bots are held under the bus by ThinkBus instead.
				if (B->State != EBotState::InBus)
				{
					uint8 Mode = Native::GetMovementMode(B->Pawn);

					if (Mode != 3 && B->FallingSince >= 0.f && Time - B->FallingSince > 0.7f)
						B->LastFallTime = Time;

					if (Mode == 1 /* walking */)
					{
						B->LastGroundLocation = B->LastKnownLocation;
						B->bHasGroundLocation = true;
						B->FallingSince = -1.f;
					}
					else if (Mode == 3 /* falling */)
					{
						if (B->FallingSince < 0.f)
							B->FallingSince = Time;
						else if (Time - B->FallingSince > (B->State == EBotState::Skydiving || B->bInBounce ? 20.f : 6.f))
						{
							// Once more while coming down: that ground doesn't hold it.
							bool bHangs = B->State == EBotState::Skydiving && ++B->PutBacks >= 2;
							FVector Back = B->bHasGroundLocation && !bHangs ? B->LastGroundLocation : B->DropLocation;

							B->FallingSince = -1.f;

							if (Back.X != 0 || Back.Y != 0) // No real spot known: leave it.
							{
								Back.Z += 150;
								B->Pawn->TeleportTo(Back, FRotator());
								LOG_WARN(LogBots, "FishBots: {} kept falling ({}), put back at {:.0f} {:.0f} {:.0f}.",
									B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot", StateName(B->State),
									(double)Back.X, (double)Back.Y, (double)Back.Z);
							}
						}
					}
					else
					{
						B->FallingSince = -1.f;
					}
				}

				// Every frame, so the attacker is known even when a bot dies between decisions.
				if (B->State != EBotState::InBus && B->State != EBotState::Warmup)
					Brain::UpdateDamage(B, Time);

				if (B->Faults >= 3) // It keeps crashing: leave it standing, but it can still be killed.
					return;

				// Movement input has to be fed every frame, decisions don't.
				bool bThink = Time >= B->NextThinkTime;

				if (bThink)
				{
					B->NextThinkTime = Time + 0.25f;
					GiveSpeeds(B);
				}

				switch (B->State)
				{
				case EBotState::Warmup:
					if (Phase >= EAthenaGamePhase::Aircraft || OverrideAircraft) // 26.x: our own bus code sets OverrideAircraft.
					{
						if (HasServerFixes())
							BoardBus(B);
						else
						{
							LeaveLobby(B);
							B->State = EBotState::InBus;
						}
					}
					else
					{
						TickLobby(B, Time, bThink);
					}
					break;

				case EBotState::InBus:
					ThinkBus(B, Time);
					break;

				case EBotState::Skydiving:
					ThinkSkydive(B, Time);
					break;

				case EBotState::Fighting:
				case EBotState::Looting:
				case EBotState::Roaming:
					if (bThink)
					{
						Stuck::Watch(B, Time);
						Nav::MarkBadSpots();
						Nav::WatchDoors(B); // Fortnite's own AI doesn't open them here.
						Smash::Watch(B, Time);
						Mobility::Watch(B, Time);
					}

					Brain::TickScope(B, Time);

					// Fortnite's own AI drives this bot, except when our brain has to step in.
					if (B->bNative && NativeAI::Drive(B, Time, bThink))
						break;

					if (Smash::Tick(B, Time, bThink) || Mobility::Tick(B, Time, bThink))
						break;

					if (B->State == EBotState::Fighting)
					{
						ThinkCombat(B, Time);
						break;
					}

					if (bThink)
					{
						if (!Brain::IsHealing(B))
							CollectNearbyPickups(B);

						ThinkGround(B, Time);
					}
					else if (Brain::IsHealing(B))
					{
						// Stand still while healing.
					}
					else if (B->State == EBotState::Roaming && B->bHasMoveTarget)
					{
						MoveTowards(B, B->MoveTarget);
					}
					else if (B->State == EBotState::Looting && B->TargetContainer)
					{
						MoveTowards(B, B->TargetContainer->GetActorLocation());
					}
					break;

				default:
					break;
				}

				if (bDebugLog && bThink)
					LOG_INFO(LogBots, "FishBots: {} {}", B->PlayerState->GetPlayerName().ToString(), StateName(B->State));
			};

			void* Address = nullptr;

			if (!RunGuarded([](void* Context) { (*(decltype(Think)*)Context)(); }, &Think, &Address))
			{
				if (++B->Faults > 10)
					continue;

				LOG_ERROR(LogBots, "FishBots: caught a crash in bot code at 0x{:x} (exe+0x{:x}, our DLL+0x{:x}, state {}), fault {} for this bot.", __int64(Address),
					__int64(Address) - __int64(GetModuleHandleW(0)), __int64(Address) - GetOurModule(), StateName(B->State), B->Faults);
			}
		}
	}

	// Called when the server restarts a match.
	inline void Reset()
	{
		for (auto B : AllBots)
			delete B;

		AllBots.clear();
		CachedDropSpots.clear();
		Drop::Reset();

		std::fill(std::begin(DistanceShots), std::end(DistanceShots), 0);
		std::fill(std::begin(DistanceHits), std::end(DistanceHits), 0);

		for (auto& Aim : TierAim) // The correction is kept, it holds for the next match too.
		{
			Aim.MatchShots = Aim.MatchHits = Aim.Heads = Aim.HeadAims = Aim.BodyAims = 0;
			Aim.MatchWanted = 0.0;
		}

		bFilledThisMatch = false;
		bFillScheduled = false;
		bStartMatchRequested = false;
		FillTotal = FillSpawned = 0;
		MoveMethodStartTime = -1.f; // A confirmed move method is kept: it's the same build next match.
		MoveMethodTries = 0;
		BotsWorld = nullptr;
		BotsWorldIndex = -1;
		OverrideAircraft = nullptr;
		BusPath = {};
		NativeAI::Reset();
		InitBotNames();
	}
}

#include "fishbots_native.h"
#include "fishbots_stuck.h"
#include "fishbots_nav.h"
#include "fishbots_smash.h"
#include "fishbots_mobility.h"
#include "fishbots_drop.h"
#include "fishbots_health.h"
#include "fishbots_deaths.h"
#include "fishbots_id.h"
#include "fishbots_blasts.h"
#include "fishbots_shots28.h"
#include "ai26.h"
