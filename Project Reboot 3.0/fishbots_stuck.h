#pragma once

// Watches walking bots, whoever drives them (our brain or Fortnite's own AI):
//
//   - Collision check: logs when a bot walked through something the server has collision for, and how often something
//     solid was in its way. That tells a movement problem from missing collision on the server.
//   - World around bots (26.x): bots make the server load the map cells around them, like players do. Without it a bot
//     far from every player can walk where the server has no walls.
//   - Rescue: a bot that stays in one place (in a tree, between rocks) first walks off with our brain, and is put on
//     the ground somewhere else if that doesn't help, so a match can always end.

#include "fishbots.h"

namespace FishBots
{
	// The game spreads the pellets itself. Pellets that hit are worked out from the damage, so headshots and falloff make
	// that number a rough one.
	inline bool CountShotgunHit(Bot* B, AFortPawn* Victim, float Damage)
	{
		auto Weapon = B->Pawn->GetCurrentWeapon();
		auto Def = Weapon ? (UFortWeaponItemDefinition*)Weapon->GetWeaponData() : nullptr;

		if (!Def || Brain::Classify(Def).Role != Brain::EWeaponRole::Shotgun)
			return false;

		static int DamageOffset = FindOffsetStruct("/Script/FortniteGame.FortBaseWeaponStats", "DmgPB", false);
		auto Row = (uint8*)Def->GetStatsRow();
		float PerPellet = Row && DamageOffset > 0 ? *(float*)(Row + DamageOffset) : 0.f;
		int Pellets = PelletsPerShot(Def);
		int Hit = PerPellet > 0.f ? (std::clamp)((int)(Damage / PerPellet + 0.5f), 1, Pellets) : 1;

		if (Now() - B->LastBlastHitTime > 0.1f)
		{
			BlastHitsCounted++;
			CountTierHit(B->Mind.Skill.Tier);
			DistanceHits[DistanceStep(B->Mind.FightDistance)]++;
		}

		B->LastBlastHitTime = Now();
		PelletHitsCounted += Hit;

		static int Logged = 0;

		if (Logged++ < 40)
			LOG_INFO(LogBots, "FishBots shotgun: {} hit for {:.0f} at {:.0f} ({}, about {} of {} pellets, {:.1f} each).", B->Pawn->GetName(), Damage,
				Dist3D(B->Pawn->GetActorLocation(), Victim->GetActorLocation()), Def->GetName(), Hit, Pellets, PerPellet);

		return true;
	}

	inline void CountHit(Bot* B)
	{
		auto Role = Brain::CurrentRole(B);
		HitsCounted[(int)Role]++;

		// Neither swings nor rockets are counted as shots, so their hits would make the aim look too good.
		if (Role == Brain::EWeaponRole::Melee || Role == Brain::EWeaponRole::Explosive)
			return;

		CountTierHit(B->Mind.Skill.Tier);
		DistanceHits[DistanceStep(B->Mind.FightDistance)]++;
	}

	namespace Smash { inline void LogSummary(); }

	namespace Stuck
	{
		constexpr float WalkOffAfter = 30.f;     // Seconds in one place before our brain walks the bot away.
		constexpr float MoveAfter = 60.f;        // ... before it's put somewhere else.
		constexpr float MoveNearPlayerAfter = 120.f; // ... when a player is close enough to see it vanish.
		// The same for a bot that hasn't got away from where it landed (roofs, trees, cliffs): nobody stands around there.
		constexpr float WalkOffAfterLanding = 8.f;
		constexpr float MoveAfterLanding = 25.f;
		constexpr double SamePlace = 300.0;
		// A bot can also keep moving a few metres to and fro (mountains, inside a building) and never get out.
		constexpr double SameArea = 1000.0;
		constexpr float LeaveAreaAfter = 25.f;
		constexpr float SmallCircle = 3000.f; // From here on there's nowhere left to go.

		struct FTrace
		{
			bool bHit = false;
			bool bFloor = false; // Something flat enough to walk on.
			std::string Name;
			UObject* Component = nullptr;
			FVector Where;
		};

		// Line trace with the collision a pawn has. Ignores the bot itself.
		inline FTrace Trace(AActor* Pawn, const FVector& Start, const FVector& End)
		{
			static FnCall Call("/Script/Engine.KismetSystemLibrary.LineTraceSingleByProfile");
			static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
			static int ComponentOffset = FindOffsetStruct("/Script/Engine.HitResult", "Component", false);
			static int NormalOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactNormal", false);
			static int PointOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactPoint", false);
			static FName Profile = UKismetStringLibrary::Conv_StringToName(L"Pawn");

			FTrace Result;
			int HitOffset = Call.Offset("OutHit");

			if (!Call.IsValid() || !Library || HitOffset == -1)
				return Result;

			Call.Reset().Set<UObject*>("WorldContextObject", Pawn).Set("Start", Start).Set("End", End).Set("ProfileName", Profile)
				.Set("bIgnoreSelf", true).Call(Library);

			Result.bHit = Call.Get<bool>("ReturnValue", false);

			if (!Result.bHit)
				return Result;

			auto Hit = Call.Params.data() + HitOffset;

			if (NormalOffset > 0)
				Result.bFloor = ((FVector*)(Hit + NormalOffset))->Z > 0.7;

			if (PointOffset > 0)
				Result.Where = *(FVector*)(Hit + PointOffset);

			auto Component = ComponentOffset > 0 ? ((TWeakObjectPtr<UObject>*)(Hit + ComponentOffset))->Get() : nullptr;
			Result.Component = Component;
			Result.Name = Component ? Component->GetFullName() : "something";
			return Result;
		}

		inline bool IsCollisionOn(AActor* Actor)
		{
			static FnCall Call("/Script/Engine.Actor.GetActorEnableCollision");

			if (!Call.IsValid())
				return true;

			Call.Reset().Call(Actor);
			return Call.Get<bool>("ReturnValue", true);
		}

		inline std::string BotName(Bot* B) { return B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot"; }

		inline UObject* AddStreamingSource(AActor* Actor)
		{
			static auto SourceClass = FindObject<UClass>("/Script/Engine.WorldPartitionStreamingSourceComponent");
			static FnCall Add("/Script/Engine.Actor.AddComponentByClass");

			if (!SourceClass || !Add.IsValid())
				return nullptr;

			FTransform Transform{};
			Transform.Rotation.W = 1;
			Transform.Scale3D = FVector(1, 1, 1);
			Add.Reset().Set<UClass*>("Class", SourceClass).Set("RelativeTransform", Transform).Call(Actor);
			auto Source = Add.Get<UObject*>("ReturnValue", nullptr);
			static int PriorityOffset = Source ? Source->GetOffset("Priority", false) : -1;

			// The map around players loads first: their own source has the lowest priority by default, this one a normal one.
			if (Source && PriorityOffset != -1)
				Source->Get<uint8>(PriorityOffset) = 255;

			return Source;
		}

		// World partition loads map cells around "streaming sources", which only players are by default. Harmless when the
		// server already has the whole map. Off with -nobotstreaming on the server's command line.
		inline void LoadWorldAround(Bot* B)
		{
			if (!HasServerFixes() || !B->Pawn || B->StreamingPawnIndex == B->PawnIndex)
				return;

			static bool bOff = std::string(GetCommandLineA()).find("-nobotstreaming") != std::string::npos;

			if (bOff)
				return;

			B->StreamingPawnIndex = B->PawnIndex;
			B->StreamingSource = AddStreamingSource(B->Pawn);
			B->StreamingSourceIndex = B->StreamingSource ? B->StreamingSource->InternalIndex : -1;

			static bool bLogged = false;

			if (!bLogged)
			{
				bLogged = true;
				LOG_INFO(LogBots, "FishBots: the map loads around bots: {}.", B->StreamingSource ? B->StreamingSource->GetFullName() : "not possible on this build");
			}
		}

		// False while the server is still loading the map around the bot, walls included.
		inline bool IsWorldLoaded(Bot* B)
		{
			static FnCall Call("/Script/Engine.WorldPartitionStreamingSourceComponent.IsStreamingCompleted");

			if (!Call.IsValid() || !B->StreamingSource || !IsLive(B->StreamingSource, B->StreamingSourceIndex))
				return true;

			Call.Reset().Call(B->StreamingSource);
			return Call.Get<bool>("ReturnValue", true);
		}

		inline double NearestPlayer(const FVector& Location)
		{
			double Nearest = 1e18;
			auto& AlivePlayers = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				if (auto PC = AlivePlayers.at(i); PC && PC->GetPawn())
					Nearest = (std::min)(Nearest, Dist2D(Location, PC->GetPawn()->GetActorLocation()));
			}

			return Nearest;
		}

		inline std::string CapsuleProfile(AActor* Pawn)
		{
			static FnCall Profile("/Script/Engine.PrimitiveComponent.GetCollisionProfileName");
			static FnCall Enabled("/Script/Engine.PrimitiveComponent.GetCollisionEnabled");
			int Offset = Pawn->GetOffset("CapsuleComponent", false);
			auto Capsule = Offset == -1 ? nullptr : Pawn->Get<UObject*>(Offset);

			if (!Capsule || !Profile.IsValid() || !Enabled.IsValid())
				return "unknown";

			Profile.Reset().Call(Capsule);
			Enabled.Reset().Call(Capsule);
			return Profile.Get<FName>("ReturnValue").ToString() + " (enabled " + std::to_string((int)Enabled.Get<uint8>("ReturnValue")) + ")";
		}

		inline double BodyYaw(AActor* Pawn)
		{
			static FnCall Call("/Script/Engine.Actor.K2_GetActorRotation");
			Call.Reset().Call(Pawn);
			return (double)Call.Get<FRotator>("ReturnValue").Yaw;
		}

		// What the server has around a few bots. No walls next to a bot in a town means the map isn't loaded there.
		inline void LogSurroundings()
		{
			static auto WallClass = FindObject<UClass>("/Script/FortniteGame.BuildingWall");

			if (!WallClass)
				return;

			auto Walls = UGameplayStatics::GetAllActorsOfClass(GetWorld(), WallClass);
			static int LevelsOffset = GetWorld()->GetOffset("Levels", false);
			int Levels = LevelsOffset == -1 ? -1 : GetWorld()->Get<TArray<UObject*>>(LevelsOffset).Num();
			int Shown = 0;

			for (auto B : AllBots)
			{
				if (Shown >= 5 || !B->IsAlive() || B->State == EBotState::InBus || B->State == EBotState::Skydiving || !HasLivePawn(B))
					continue;

				Shown++;
				auto Location = B->Pawn->GetActorLocation();
				int Near = 0;

				for (int i = 0; i < Walls.Num(); ++i)
				{
					if (Walls.at(i) && Dist3D(Walls.at(i)->GetActorLocation(), Location) < 3000)
						Near++;
				}

				LOG_INFO(LogBots, "FishBots: {} walls within 30 m of {} at {:.0f} {:.0f} {:.0f}, nearest player {:.0f} away, capsule {}.", Near, BotName(B),
					(double)Location.X, (double)Location.Y, (double)Location.Z, NearestPlayer(Location), CapsuleProfile(B->Pawn));

				auto View = Brain::GetControlRotation(B->Controller);
				LOG_INFO(LogBots, "FishBots: {} looks at yaw {:.0f} pitch {:.0f}, its body faces {:.0f} (driven by {}).", BotName(B), (double)View.Yaw, (double)View.Pitch,
					BodyYaw(B->Pawn), B->bNative && !B->bTreePaused ? "Fortnite's AI" : "our brain");
			}

			LOG_INFO(LogBots, "FishBots: the server has {} walls in {} levels.", Walls.Num(), Levels);
			Walls.Free();
		}

		// FISH was shot through a wall: what the server had between the two, for the first hits on players.
		inline void LogHitOnPlayer(Bot* B, AFortPawn* Victim)
		{
			static int Logged = 0;
			static auto WallClass = FindObject<UClass>("/Script/FortniteGame.BuildingWall");

			if (Logged >= 100 || !WallClass || !B->Pawn)
				return;

			Logged++;
			FVector From = B->Pawn->GetActorLocation(), To = Victim->GetActorLocation();
			From.Z += 60;
			auto Between = Trace(B->Pawn, From, To);
			double Length = (std::max)(1.0, Dist2D(From, To));
			int Near = 0;
			std::string Names;
			auto Walls = UGameplayStatics::GetAllActorsOfClass(GetWorld(), WallClass);

			for (int i = 0; i < Walls.Num(); ++i)
			{
				auto Wall = Walls.at(i);

				if (!Wall)
					continue;

				// How far the wall is from the line of the shot.
				auto Where = Wall->GetActorLocation();
				double Along = (std::clamp)(((Where.X - From.X) * (To.X - From.X) + (Where.Y - From.Y) * (To.Y - From.Y)) / (Length * Length), 0.0, 1.0);
				FVector Closest(From.X + (To.X - From.X) * Along, From.Y + (To.Y - From.Y) * Along, Where.Z);

				if (Dist2D(Where, Closest) > 300 || std::abs(Where.Z - From.Z) > 500)
					continue;

				if (Near++ < 5)
					Names += Wall->GetName() + (IsCollisionOn(Wall) ? "" : " (collision OFF)") + " ";
			}

			Walls.Free();
			LOG_INFO(LogBots, "FishBots: {} hit a player from {:.0f} away at {:.0f} {:.0f} {:.0f}; between them: {}; {} walls along the shot: {}; map loaded there {}.", BotName(B),
				Dist3D(From, To), (double)From.X, (double)From.Y, (double)From.Z, Between.bHit ? Between.Name : "nothing", Near, Names, IsWorldLoaded(B));
		}

		inline int LoadChecks = 0, LoadChecksWaiting = 0;
		inline int Steps = 0, StepsThrough = 0, StepsBlocked = 0, StepsNoCollision = 0;
		inline float NextSummaryTime = -1.f;
		inline float NextSpotRefresh = -1.f;

		inline int PacingEnded = 0;
		inline int WalkedFight = 0, WalkedOurs = 0, WalkedNative = 0, BackFight = 0, BackOurs = 0, BackNative = 0;

		// Counts steps where the body faces away from where it goes. A bot that Fortnite's AI walks backwards is made to look
		// ahead for a moment: that AI can't fight on this server, so it has nobody to keep an eye on.
		inline void CheckBackwards(Bot* B, const FVector& From, const FVector& Location, float Time)
		{
			bool bNative = B->bNative && !B->bTreePaused, bFight = !bNative && B->State == EBotState::Fighting;
			double Yaw = LookAt(FVector(From.X, From.Y, 0), FVector(Location.X, Location.Y, 0)).Yaw;
			bool bBack = std::abs(Brain::NormalizeAngle((float)(Yaw - BodyYaw(B->Pawn)))) > 120.f;

			(bNative ? WalkedNative : bFight ? WalkedFight : WalkedOurs)++;
			B->BackwardSteps = bBack ? B->BackwardSteps + 1 : 0;

			if (bBack)
				(bNative ? BackNative : bFight ? BackFight : BackOurs)++;

			if (!bNative || !HasServerFixes() || !Native::IsAIController(B->Controller))
			{
				B->FaceWalkUntil = -1.f; // Our brain clears the focus itself when it takes the view.
				return;
			}

			static FnCall SetFocalPoint("/Script/AIModule.AIController.K2_SetFocalPoint");
			static FnCall ClearFocus("/Script/AIModule.AIController.K2_ClearFocus");

			if (!SetFocalPoint.IsValid() || !ClearFocus.IsValid())
				return;

			if (B->BackwardSteps >= 2)
			{
				static int Logged = 0;

				if (B->FaceWalkUntil < 0.f && Logged++ < 20)
					LOG_INFO(LogBots, "FishBots: Fortnite's AI walks {} backwards, it looks ahead now.", BotName(B));

				B->FaceWalkUntil = Time + 3.f;
			}

			if (B->FaceWalkUntil < 0.f)
				return;

			if (Time < B->FaceWalkUntil)
			{
				double Length = (std::max)(1.0, Dist2D(From, Location));
				FVector Ahead(Location.X + (Location.X - From.X) / Length * 3000.0, Location.Y + (Location.Y - From.Y) / Length * 3000.0, Location.Z + 50.0);
				SetFocalPoint.Reset().Set("FP", Ahead).Call(B->Controller);
			}
			else
			{
				ClearFocus.Reset().Call(B->Controller);
				B->FaceWalkUntil = -1.f;
			}
		}

		// Compares where the bot is with where it was at its last decision (0.25s ago).
		inline void CheckCollision(Bot* B, const FVector& Location, float Time)
		{
			FVector From = B->LastStepLocation;
			bool bHasStep = B->LastStepTime >= 0.f && Time - B->LastStepTime < 0.6f;

			B->LastStepLocation = Location;
			B->LastStepTime = Time;

			// Only real walking steps: not standing still, falling or a teleport.
			double Moved = Dist2D(From, Location);

			if (!bHasStep || Moved < 30 || Moved > 500 || Native::GetMovementMode(B->Pawn) != 1)
				return;

			Steps++;
			CheckBackwards(B, From, Location, Time);
			LoadChecks++;
			bool bLoaded = IsWorldLoaded(B);

			if (!bLoaded)
				LoadChecksWaiting++;

			if (!IsCollisionOn(B->Pawn))
				StepsNoCollision++;

			auto Through = Trace(B->Pawn, From, Location);

			if (Through.bHit && !Through.bFloor)
			{
				static int Logged = 0;
				StepsThrough++;

				if (Logged++ < 30)
					LOG_WARN(LogBots, "FishBots: {} walked through {} at {:.0f} {:.0f} {:.0f} (driven by {}, collision {}, map loaded there {}).", BotName(B), Through.Name,
						(double)Location.X, (double)Location.Y, (double)Location.Z, B->bNative && !B->bTreePaused ? "Fortnite's AI" : "our brain",
						IsCollisionOn(B->Pawn) ? "on" : "OFF", bLoaded);
			}

			FVector Ahead = Location;
			Ahead.X += (Location.X - From.X) / Moved * 150.0;
			Ahead.Y += (Location.Y - From.Y) / Moved * 150.0;
			auto InTheWay = Trace(B->Pawn, Location, Ahead);

			if (InTheWay.bHit && !InTheWay.bFloor)
			{
				static int Logged = 0;
				StepsBlocked++;

				if (Logged++ < 20)
					LOG_INFO(LogBots, "FishBots: {} has {} in its way at {:.0f} {:.0f} {:.0f}.", BotName(B), InTheWay.Name,
						(double)Location.X, (double)Location.Y, (double)Location.Z);
			}
		}

		// In two test matches on 26.30 no bot's gun or pickaxe worked for minutes, all over the map. Says how many pull the
		// trigger without a shot, and what the game says about a few of those guns.
		inline void LogSilentGuns(float Time)
		{
			int Silent = 0, Shooting = 0, Told = 0;
			static int Logged = 0;

			for (auto B : AllBots)
			{
				if (!B->IsAlive() || !HasLivePawn(B) || B->State != EBotState::Fighting)
					continue;

				if (Time >= B->LastShotTime && Time - B->LastShotTime < 10.f)
				{
					Shooting++;
					continue;
				}

				auto Weapon = B->Pawn->GetCurrentWeapon();

				if (!B->bFiring || !Weapon || Time - B->Mind.TriggerSince < 3.f)
					continue;

				Silent++;

				if (Told++ < 2 && Logged++ < 60)
					LOG_INFO(LogBots, "FishBots: {} pulls the trigger of {} for {:.0f}s without a shot: ammo {}, can fire {}, last shot {:.2f}, time now {:.2f}, movement mode {} {}.", BotName(B),
						Weapon->GetName(), Time - B->Mind.TriggerSince, Weapon->GetAmmoCount(), Native::CanFire(Weapon), Native::LastFireTime(Weapon), Time, (int)Native::GetMovementMode(B->Pawn),
						(int)Native::GetCustomMode(B->Pawn));
			}

			if (Silent > 0)
				LOG_INFO(LogBots, "FishBots: {} bots pull the trigger without a shot, {} fired in the last 10s.", Silent, Shooting);
		}

		inline void LogSummary(float Time)
		{
			if (NextSummaryTime < 0.f || NextSummaryTime > Time + 60.f)
				NextSummaryTime = Time + 30.f;

			if (Time < NextSummaryTime)
				return;

			NextSummaryTime = Time + 30.f;
			LogSilentGuns(Time);

			if (Steps > 0)
				LOG_INFO(LogBots, "FishBots collision: {} steps, {} through something solid, {} with something solid ahead, {} with collision off.",
					Steps, StepsThrough, StepsBlocked, StepsNoCollision);

			if (LoadChecks > 0)
				LOG_INFO(LogBots, "FishBots: the map around walking bots was still loading in {} of {} checks.", LoadChecksWaiting, LoadChecks);

			if (WalkedFight + WalkedOurs + WalkedNative > 0)
				LOG_INFO(LogBots, "FishBots walking backwards: {} of {} steps in fights, {} of {} with our brain otherwise, {} of {} with Fortnite's AI.", BackFight, WalkedFight,
					BackOurs, WalkedOurs, BackNative, WalkedNative);

			if (PacingEnded > 0)
				LOG_INFO(LogBots, "FishBots: {} bots were pacing back and forth and got sent elsewhere.", PacingEnded);

			PacingEnded = 0;
			WalkedFight = WalkedOurs = WalkedNative = BackFight = BackOurs = BackNative = 0;
			LoadChecks = LoadChecksWaiting = 0;
			Steps = StepsThrough = StepsBlocked = StepsNoCollision = 0;

			Nav::LogSummary();
			Smash::LogSummary();

			static const char* RoleNames[] = { "other", "pickaxe", "shotgun", "SMG", "pistol", "rifle", "sniper", "explosive", "heal", "other" };
			int Shots = 0, Hits = 0;
			std::string PerRole;

			for (int i = 0; i < (int)std::size(RoleNames); ++i)
			{
				Shots += ShotsCounted[i];
				Hits += HitsCounted[i];

				if (ShotsCounted[i] + HitsCounted[i] > 0)
					PerRole += std::string(PerRole.empty() ? "" : ", ") + RoleNames[i] + " " + std::to_string(HitsCounted[i]) + " of " + std::to_string(ShotsCounted[i]);
			}

			if (Shots + Hits > 0)
				LOG_INFO(LogBots, "FishBots accuracy: {} shots, {} hits ({}%): {}.", Shots, Hits, Shots > 0 ? Hits * 100 / Shots : 0, PerRole);

			if (BlastsCounted > 0)
				LOG_INFO(LogBots, "FishBots shotgun accuracy: {} blasts, {} hit ({}%); {} pellets, about {} hit ({}%).", BlastsCounted, BlastHitsCounted,
					BlastHitsCounted * 100 / BlastsCounted, PelletsCounted, PelletHitsCounted, PelletHitsCounted * 100 / PelletsCounted);

			if (Shots + BlastsCounted > 0)
			{
				LOG_INFO(LogBots, "FishBots hits by distance so far: {} of {} within 15 m, {} of {} to 35 m, {} of {} to 60 m, {} of {} further.", DistanceHits[0], DistanceShots[0],
					DistanceHits[1], DistanceShots[1], DistanceHits[2], DistanceShots[2], DistanceHits[3], DistanceShots[3]);

				for (int i = 0; i < (int)std::size(Tiers); ++i)
				{
					auto& Aim = TierAim[i];

					if (Aim.MatchShots > 0)
						LOG_INFO(LogBots, "FishBots {} bots so far: {} of {} shots hit ({:.1f}%, wanted {:.0f} to {:.0f}%), {} headshots, {} of {} aims at a body went for the head, aim corrected by {:.2f}.",
							Tiers[i].Name, Aim.MatchHits, Aim.MatchShots, Aim.MatchHits * 100.0 / Aim.MatchShots, Tiers[i].MinHits * 100.f, Tiers[i].MaxHits * 100.f,
							Aim.Heads, Aim.HeadAims, Aim.HeadAims + Aim.BodyAims, Aim.Scale);
				}
			}

			std::fill(std::begin(ShotsCounted), std::end(ShotsCounted), 0);
			std::fill(std::begin(HitsCounted), std::end(HitsCounted), 0);
			BlastsCounted = BlastHitsCounted = PelletsCounted = PelletHitsCounted = 0;

			static int Logged = 0;

			if (Logged++ < 10)
				LogSurroundings();
		}

		inline std::vector<int> Rescued; // Controllers of bots that were put elsewhere, for the test (botscore.h).

		struct FStuckSpot { FVector Where; float Time; };
		inline std::vector<FStuckSpot> StuckSpots; // Where bots got stuck, so no bot is put there again soon.

		// Puts the bot at the nearest chest that is loaded, inside the storm circle and out of the players' sight.
		inline bool MoveElsewhere(Bot* B, const FVector& Location, float Time)
		{
			if (NextSpotRefresh > Time + 60.f)
				NextSpotRefresh = -1.f; // The clock restarted with a new match.

			if (Time >= NextSpotRefresh)
			{
				NextSpotRefresh = Time + 30.f;
				CacheDropSpots();
			}

			FVector Center;
			float Radius = 0.f;
			bool bHasCircle = GetSafeZone(Center, Radius);
			std::vector<FVector> Spots;

			std::erase_if(StuckSpots, [&](const FStuckSpot& Old) { return Old.Time > Time || Time - Old.Time > 300.f; });
			StuckSpots.push_back({ Location, Time });

			for (auto& Spot : CachedDropSpots)
			{
				if (std::any_of(StuckSpots.begin(), StuckSpots.end(), [&](const FStuckSpot& Old) { return Dist2D(Spot, Old.Where) < 1500; }))
					continue;

				if (Dist2D(Spot, Location) > 1500 && NearestPlayer(Spot) > 3000 && (!bHasCircle || Dist2D(Spot, Center) < Radius))
					Spots.push_back(Spot);
			}

			std::sort(Spots.begin(), Spots.end(), [&](const FVector& A, const FVector& C) { return Dist2D(A, Location) < Dist2D(C, Location); });

			int Tried = 0;

			for (size_t i = 0; i < Spots.size() && Tried < 5; ++i)
			{
				FVector To = Spots.at(i), Below = Spots.at(i);
				To.Z += 150;
				Below.Z -= 300;

				if (!Trace(B->Pawn, To, Below).bHit) // A chest over nothing: the bot would fall.
					continue;

				++Tried;
				B->Pawn->TeleportTo(To, FRotator());

				if (Dist2D(B->Pawn->GetActorLocation(), Location) > 1000) // The game refuses spots the bot doesn't fit in.
				{
					B->LastGroundLocation = To;
					StuckSpots.push_back({ To, Time }); // Not the next one too: two in a row fell to their death from one place.
					return true;
				}
			}

			return false;
		}

		// A bot can come to rest on something and still count as skydiving or gliding. It can't walk then, so end that. True when
		// it did.
		inline bool FinishLanding(Bot* B, float Time)
		{
			uint8 Custom = Native::GetCustomMode(B->Pawn);

			if (!HasServerFixes() || (Custom != Native::Gliding && Custom != Native::Freefall))
			{
				B->AirSince = -1.f;
				return false;
			}

			auto Location = B->Pawn->GetActorLocation();

			if (B->AirSince < 0.f || B->AirSince > Time || Dist3D(Location, B->AirAnchor) > 50)
			{
				B->AirAnchor = Location;
				B->AirSince = Time;
				return false;
			}

			if (Time - B->AirSince < 2.f)
				return false;

			B->AirSince = -1.f;
			bool bDone = Native::StartFalling(B->Pawn);
			static int Logged = 0;

			if (Logged++ < 40)
			{
				FVector Below = Location;
				Below.Z -= 400;
				auto On = Trace(B->Pawn, Location, Below);
				LOG_INFO(LogBots, "FishBots: {} came to rest while {} at {:.0f} {:.0f} {:.0f} on {}, {} (movement mode {} now).", BotName(B),
					Custom == Native::Gliding ? "gliding" : "skydiving", (double)Location.X, (double)Location.Y, (double)Location.Z, On.bHit ? On.Name : "nothing",
					bDone ? "made it land" : "can't make it land on this build", (int)Native::GetMovementMode(B->Pawn));
			}

			return bDone;
		}

		// Walking back and forth between the same spots, for whatever reason: back within 4 m of a place it had left by more
		// than 7 m, three times within 45 seconds. Our brain then takes it well away from there.
		inline void WatchPacing(Bot* B, const FVector& Location, float Time)
		{
			constexpr float Every = 2.f, Window = 45.f;

			if (!HasServerFixes() || B->State == EBotState::Fighting || B->bFiring || B->bBouncing || Native::GetMovementMode(B->Pawn) != 1)
			{
				B->Trail.clear();
				B->Returns = 0;
				return;
			}

			if (!B->Trail.empty() && B->Trail.back().first > Time) // A new match.
			{
				B->Trail.clear();
				B->LastReturnTime = -100.f;
				B->PaceUntil = -1.f;
				B->Returns = 0;
			}

			if (!B->Trail.empty() && Time - B->Trail.back().first < Every)
				return;

			while (!B->Trail.empty() && Time - B->Trail.front().first > Window)
				B->Trail.erase(B->Trail.begin());

			if (Time - B->LastReturnTime > Window * 0.5f)
				B->Returns = 0;

			double Furthest = 0;
			bool bBack = false;

			// Newest first: how far it got from here since it was last here.
			for (int i = (int)B->Trail.size() - 1; i >= 0 && !bBack; --i)
			{
				double Away = Dist3D(B->Trail[i].second, Location);
				Furthest = (std::max)(Furthest, Away);
				bBack = Away < 400 && Furthest > 700;
			}

			B->Trail.push_back({ Time, Location });

			if (!bBack || Time - B->LastReturnTime < 5.f)
				return;

			B->LastReturnTime = Time;

			if (++B->Returns < 3)
				return;

			static int Logged = 0;

			if (Logged++ < 60)
				LOG_INFO(LogBots, "FishBots: {} paces back and forth at {:.0f} {:.0f} {:.0f}, up to {:.0f} away ({}, driven by {}, {}, {}), sending it elsewhere.", BotName(B),
					(double)Location.X, (double)Location.Y, (double)Location.Z, Furthest, StateName(B->State), B->bNative && !B->bTreePaused ? "Fortnite's AI" : "our brain",
					B->TargetContainer ? "wants a chest" : B->bHasMoveTarget ? "has a goal" : "no goal", B->Path.empty() ? "no path" : B->bPathPartial ? "part of a path" : "a path");

			PacingEnded++;
			B->Returns = 0;
			B->Trail.clear();

			if (B->TargetContainer)
			{
				B->SkippedContainers.push_back(B->TargetContainerIndex);
				SetContainer(B, nullptr);
			}

			B->State = EBotState::Roaming;
			B->Heading = RandomRange(-180.f, 180.f);
			Brain::PickRoamTarget(B);
			B->PathSide = -B->PathSide;
			B->PathTime = -100.f;
			B->PaceUntil = (std::max)(B->PaceUntil, Time + 20.f);
		}

		// Shooting (or breaking something), so it stays where it is on purpose. In a fight only real shots count: some bots
		// stood there for minutes pulling the trigger of a gun that didn't fire.
		inline bool IsShooting(Bot* B, float Time)
		{
			if (B->State != EBotState::Fighting)
				return B->bFiring;

			return Time >= B->LastShotTime && Time - B->LastShotTime < 3.f;
		}

		// Seconds the bot has been in the same area without shooting. Sends it elsewhere on foot once that takes too long.
		inline float WatchArea(Bot* B, const FVector& Location, float Time)
		{
			FVector Center;
			float Radius = 0.f;
			bool bNowhereToGo = GetSafeZone(Center, Radius) && Radius < SmallCircle;

			if (B->AreaSince < 0.f || B->AreaSince > Time || IsShooting(B, Time) || bNowhereToGo || Dist3D(Location, B->AreaAnchor) > SameArea)
			{
				B->AreaAnchor = Location;
				B->AreaSince = Time;
				B->bAreaWalkedOff = false;
				return 0.f;
			}

			float Around = Time - B->AreaSince;

			if (Around > LeaveAreaAfter && !B->bAreaWalkedOff && !Brain::IsHealing(B))
			{
				B->bAreaWalkedOff = true;
				static int Logged = 0;

				if (Logged++ < 60)
					LOG_INFO(LogBots, "FishBots: {} hasn't got further than {:.0f} m in {:.0f}s at {:.0f} {:.0f} {:.0f} (movement mode {}, {}, {}), sending it elsewhere.", BotName(B),
						SameArea / 100, Around, (double)Location.X, (double)Location.Y, (double)Location.Z, (int)Native::GetMovementMode(B->Pawn), StateName(B->State),
						B->Path.empty() ? "no path" : B->bPathPartial ? "part of a path" : "a path");

				if (B->State == EBotState::Fighting) // Nobody it can shoot from here.
				{
					static int LoggedFights = 0;
					auto Weapon = B->Pawn->GetCurrentWeapon();

					if (LoggedFights++ < 40)
						LOG_INFO(LogBots, "FishBots: {} leaves its fight: {} {:.0f} away, holds {} (ammo {}), trigger {}, last shot {:.0f}s ago.", BotName(B), B->Target ? "enemy" : "no enemy",
							B->Target ? Dist3D(Location, B->Target->GetActorLocation()) : 0.0, Weapon ? Weapon->GetName() : "nothing", Weapon ? Weapon->GetAmmoCount() : -1,
							B->bFiring ? "pulled" : "not pulled", (std::min)(Time - B->LastShotTime, 999.f));

					StopFiring(B);
					SetTarget(B, nullptr);
					B->Mind.LastEnemy = nullptr;
					B->Mind.bAimInitialised = false;
					B->NoFightUntil = Time + 15.f;
				}

				if (B->TargetContainer)
				{
					B->SkippedContainers.push_back(B->TargetContainerIndex);
					SetContainer(B, nullptr);
				}

				B->State = EBotState::Roaming;
				B->Heading = RandomRange(-180.f, 180.f);
				Brain::PickRoamTarget(B);
				B->PathSide = -B->PathSide;
				B->PathTime = -100.f;
				B->PaceUntil = (std::max)(B->PaceUntil, Time + 30.f);
			}

			return Around;
		}

		// Called at every decision of a bot on the ground.
		inline void Watch(Bot* B, float Time)
		{
			auto Location = B->Pawn->GetActorLocation();

			LoadWorldAround(B); // Also after a lost pawn was replaced.
			CheckCollision(B, Location, Time);
			LogSummary(Time);
			FinishLanding(B, Time);
			WatchPacing(B, Location, Time);
			float Around = WatchArea(B, Location, Time);

			// A bot that is shooting stays where it is on purpose.
			if (B->StuckSince < 0.f || IsShooting(B, Time) || Dist3D(Location, B->StuckAnchor) > SamePlace)
			{
				if (B->StuckSince >= 0.f && Dist3D(Location, B->StuckAnchor) > SamePlace)
					B->bLeftLandingSpot = true;

				B->StuckAnchor = Location;
				B->StuckSince = Time;
				B->WalkOffUntil = -1.f;

				if (Around < MoveAfter)
					return;
			}

			float Still = Time - B->StuckSince;

			bool bLanding = HasServerFixes() && !B->bLeftLandingSpot;

			if (Still > (bLanding ? WalkOffAfterLanding : WalkOffAfter) && B->WalkOffUntil < 0.f)
			{
				FVector Below = Location;
				Below.Z -= 400;
				auto On = Trace(B->Pawn, Location, Below);

				LOG_INFO(LogBots, "FishBots: {} has been in one place for {:.0f}s at {:.0f} {:.0f} {:.0f} (movement mode {} {}, on {}, {}{}), walking it away.", BotName(B),
					Still, (double)Location.X, (double)Location.Y, (double)Location.Z, (int)Native::GetMovementMode(B->Pawn), (int)Native::GetCustomMode(B->Pawn),
					On.bHit ? On.Name : "nothing", StateName(B->State), bLanding ? ", where it landed" : "");

				if (!bLanding) // A roof or a tree it landed on is no place on a route.
					ReportBadSpot(Location);

				B->WalkOffUntil = B->StuckSince + MoveNearPlayerAfter + 10.f; // Until it gets away or is moved.

				// Well away: after a few metres Fortnite's AI took over again and walked it straight back. Stuck twice at the same
				// spot, it stays with our brain for some minutes.
				bool bAgain = B->bWasStuck && Dist2D(B->LastStuckSpot, Location) < 1500;
				B->PaceUntil = Time + (bAgain ? 180.f : 30.f);
				B->LastStuckSpot = Location;
				B->bWasStuck = true;
				B->Heading = RandomRange(-180.f, 180.f);
				B->bHasMoveTarget = false;
				SetContainer(B, nullptr);

				if (B->State == EBotState::Looting)
					B->State = EBotState::Roaming;
			}

			Still = (std::max)(Still, Around);

			if (Still < (bLanding ? MoveAfterLanding : MoveAfter) || Time < B->NextRescueTime || (Still < MoveNearPlayerAfter && NearestPlayer(Location) < 5000))
				return;

			B->NextRescueTime = Time + 10.f;

			if (!MoveElsewhere(B, Location, Time))
			{
				LOG_WARN(LogBots, "FishBots: {} is stuck and there is no free spot to put it, trying again in 10s.", BotName(B));
				return;
			}

			if (TestMode::IsOn())
				Rescued.push_back(B->ControllerIndex);

			auto To = B->Pawn->GetActorLocation();
			LOG_WARN(LogBots, "FishBots: {} was stuck for {:.0f}s, moved to {:.0f} {:.0f} {:.0f}.", BotName(B), Still, (double)To.X, (double)To.Y, (double)To.Z);

			B->bLeftLandingSpot = true;
			B->StuckSince = B->AreaSince = B->LastStepTime = B->WalkOffUntil = -1.f;
			B->bHasMoveTarget = false;
		}
	}
}
