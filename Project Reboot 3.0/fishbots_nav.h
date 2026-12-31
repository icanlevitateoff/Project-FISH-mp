#pragma once

// How bots driven by our brain find their way and look around on 26.x:
//
//   - Steer: walks along a path on the bots' navmesh (ai26.h) instead of straight at the goal, so bots go around walls.
//   - OpenDoorAhead: opens a closed door the bot is standing at.
//   - MarkBadSpots: makes places where bots got stuck in earlier matches (badspots.h) expensive to walk through, for our brain
//     and Fortnite's own AI alike. Off with -nobadspots on the server's command line.
//   - WatchDoors: the same for every bot that is held up, also while Fortnite's own AI drives it.
//   - Look: turns the view smoothly to where the bot is going, with glances to the sides, like a player.

#include "fishbots.h"
#include "net26.h"
#include "ActorComponent.h"

namespace FishBots
{
	namespace Nav
	{
		constexpr double MaxPathDistance = 4000.0; // The navmesh only exists around bots (5000 units), so go in legs.

		inline UObject* GetLibrary()
		{
			static auto Library = FindObject<UObject>("/Script/NavigationSystem.Default__NavigationSystemV1");
			return Library;
		}

		inline int Paths = 0, PathsPartial = 0, PathsFailed = 0, DoorsOpened = 0;
		inline bool bHasNavmesh = false; // Found a path at least once. Only 26.x, 27.11 and 28.00 make a navmesh so far (ai26.h).
		inline int NoMapHere = 0, NoWay = 0, OtherGoals = 0, Drops = 0, DropsDone = 0;

		// The nearest place on the navmesh. False when there is none within Extent.
		inline bool ToNavmesh(const FVector& Point, const FVector& Extent, FVector& Out)
		{
			static FnCall Project("/Script/NavigationSystem.NavigationSystemV1.K2_ProjectPointToNavigation");

			if (!Project.IsValid())
				return false;

			Project.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("Point", Point).Set("QueryExtent", Extent).Call(GetLibrary());

			if (!Project.Get<bool>("ReturnValue", false))
				return false;

			Out = Project.Get<FVector>("ProjectedLocation", Point);
			return true;
		}

		inline int BadMarked = 0, BadWaysDropped = 0, BadWaysTaken = 0;

		// Expensive instead of closed: a chest behind a bad door can still be reached when there's no other way.
		inline bool MarkBadSpot(const FVector& Center)
		{
			static auto PointClass = FindObject<UClass>(L"/Script/Engine.TargetPoint"); // An empty actor with a place in the world.
			static auto ModifierClass = FindObject<UClass>(L"/Script/NavigationSystem.NavModifierComponent");
			static auto AreaClass = FindObject<UClass>(L"/Script/NavigationSystem.NavArea_Obstacle");
			static FnCall Add("/Script/Engine.Actor.AddComponentByClass");
			static FnCall Finish("/Script/Engine.Actor.FinishAddComponent");

			if (!PointClass || !ModifierClass || !AreaClass || !Add.IsValid() || !Finish.IsValid())
				return false;

			auto Point = GetWorld()->SpawnActor<AActor>(PointClass, Center, FQuat(), FVector(1, 1, 1),
				CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));

			if (!Point)
				return false;

			FTransform Transform{};
			Transform.Rotation.W = 1;
			Transform.Scale3D = FVector(1, 1, 1);
			Add.Reset().Set<UClass*>("Class", ModifierClass).Set("RelativeTransform", Transform).Set("bDeferredFinish", true).Call(Point);
			auto Modifier = Add.Get<UObject*>("ReturnValue", nullptr);
			int AreaOffset = Modifier ? Modifier->GetOffset("AreaClass", false) : -1, ExtentOffset = Modifier ? Modifier->GetOffset("FailsafeExtent", false) : -1;

			if (AreaOffset == -1 || ExtentOffset == -1) // Never finished, so it does nothing.
				return false;

			// Read when it's finished: its size (half of it each way) and what the ground there counts as.
			Modifier->Get<UObject*>(AreaOffset) = AreaClass;
			Modifier->Get<FVector>(ExtentOffset) = FVector(BadSpots::Width / 2, BadSpots::Width / 2, BadSpots::Height / 2);
			Finish.Reset().Set<UObject*>("Component", Modifier).Set("RelativeTransform", Transform).Call(Point);
			return true;
		}

		// Once per match, a few places at every decision of a bot, so it isn't felt.
		inline void MarkBadSpots()
		{
			static bool bOff = std::string(GetCommandLineA()).find("-nobadspots") != std::string::npos;
			static UObject* MarkedWorld = nullptr;
			static int MarkedWorldIndex = -1;
			static std::vector<FVector> ToMark;
			static bool bFailed = false;

			// Only where the navmesh is ours, and once it has given a path.
			if (bOff || bFailed || !bHasNavmesh || Fortnite_Version < 26)
				return;

			auto World = (UObject*)GetWorld();

			if (World != MarkedWorld || World->InternalIndex != MarkedWorldIndex)
			{
				MarkedWorld = World;
				MarkedWorldIndex = World->InternalIndex;
				BadMarked = 0;
				ToMark.clear();
				BadSpots::Prepare();

				for (auto& [Cell, Spot] : BadSpots::Spots)
				{
					if (Spot.Matches >= BadSpots::MatchesNeeded && ToMark.size() < 2000)
						ToMark.push_back(FVector((Cell[0] + 0.5) * BadSpots::Width, (Cell[1] + 0.5) * BadSpots::Width, (Cell[2] + 0.5) * BadSpots::Height));
				}
			}

			for (int i = 0; i < 3 && !ToMark.empty(); ++i)
			{
				static FVector Center;
				static bool bDone = false;
				void* Address = nullptr;
				Center = ToMark.back();
				ToMark.pop_back();
				bDone = false;

				if (!RunGuarded([](void*) { bDone = MarkBadSpot(Center); }, nullptr, &Address))
					LOG_ERROR(LogBots, "FishBots: caught a crash while marking a bad place at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));

				if (!bDone)
				{
					bFailed = true;
					LOG_WARN(LogBots, "FishBots: this build can't mark bad places on the navmesh, only our brain avoids them.");
					return;
				}

				if (++BadMarked; ToMark.empty())
					LOG_INFO(LogBots, "FishBots: marked {} places on the navmesh where bots got stuck in earlier matches.", BadMarked);
			}
		}

		// Another way when this one leads past a bad place. Only for bots that just walk around: chests and the storm come first.
		inline bool DropBadWay(Bot* B, const FVector& Location)
		{
			static bool bOff = std::string(GetCommandLineA()).find("-nobadspots") != std::string::npos;

			if (bOff || B->Path.empty())
				return false;

			std::vector<FVector> Points{ Location };
			Points.insert(Points.end(), B->Path.begin(), B->Path.end());

			if (!BadSpots::Crosses(Points))
			{
				B->BadWays = 0;
				return false;
			}

			// After a few tries any way will do.
			if (B->State != EBotState::Roaming || B->TargetContainer || B->bBouncing || B->BadWays >= 3 || IsInStorm(Location))
			{
				BadWaysTaken++;
				return false;
			}

			B->BadWays++;
			BadWaysDropped++;
			GiveUpOnGoal(B, Location);
			return true;
		}

		// Fills B->Path with the way to Goal, which is on the navmesh.
		inline bool FindWay(Bot* B, const FVector& From, const FVector& Goal)
		{
			static FnCall Find("/Script/NavigationSystem.NavigationSystemV1.FindPathToLocationSynchronously");
			static FnCall Partial("/Script/NavigationSystem.NavigationPath.IsPartial");

			B->Path.clear();
			B->PathIndex = 0;
			B->bPathPartial = false;

			if (!Find.IsValid())
				return false;

			Find.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("PathStart", From).Set("PathEnd", Goal)
				.Set<AActor*>("PathfindingContext", B->Pawn).Call(GetLibrary());

			auto Path = Find.Get<UObject*>("ReturnValue", nullptr);
			static int PointsOffset = Path ? Path->GetOffset("PathPoints", false) : -1;

			if (!Path || PointsOffset == -1)
				return false;

			auto& Points = Path->Get<TArray<FVector>>(PointsOffset);

			if (Points.Num() < 2)
				return false;

			bHasNavmesh = true;

			for (int i = 1; i < Points.Num(); ++i) // The first point is where the bot stands.
				B->Path.push_back(Points.at(i));

			if (Partial.IsValid())
			{
				Partial.Reset().Call(Path);
				B->bPathPartial = Partial.Get<bool>("ReturnValue", false);
			}

			return true;
		}

		// Fills B->Path. False when there is no navmesh or no way at all.
		inline bool FindPath(Bot* B, const FVector& Location, const FVector& Destination)
		{
			B->Path.clear();
			B->PathIndex = 0;
			B->bPathPartial = false;
			B->bSideLeg = false;

			if (!GetLibrary())
				return false;

			FVector From;

			// Next to it is fine: bots stand on edges and props the navmesh leaves out.
			if (!ToNavmesh(Location, FVector(50, 50, 200), From) && !ToNavmesh(Location, FVector(250, 250, 300), From))
			{
				NoMapHere++;
				return false;
			}

			double Distance = Dist2D(Location, Destination);
			bool bLeg = Distance > MaxPathDistance;
			double Angle = std::atan2((double)(Destination.Y - Location.Y), (double)(Destination.X - Location.X));
			std::vector<FVector> PartWay;

			// The goal itself, or a leg towards it. Without a place to stand or a way there: nearer, then off to the sides.
			struct FTry { double Length, Turn; };
			static constexpr FTry Tries[] = { { 1.0, 0.0 }, { 0.6, 0.0 }, { 0.3, 0.0 }, { 0.6, 0.6 }, { 0.6, -0.6 }, { 0.4, 1.2 }, { 0.4, -1.2 } };

			for (auto& Try : Tries)
			{
				bool bFirst = &Try == Tries;
				double Length = (std::min)(Distance, MaxPathDistance) * Try.Length;

				if (!bFirst && !bLeg) // Another spot nearby isn't what it wants.
					break;

				double Turn = B->PathSide < 0.0 ? -Try.Turn : Try.Turn; // The side it took last time first.
				FVector Goal = Destination;

				if (bLeg || !bFirst)
				{
					Goal.X = Location.X + std::cos(Angle + Turn) * Length;
					Goal.Y = Location.Y + std::sin(Angle + Turn) * Length;
				}

				// Roam goals and legs have a made-up height: use the nearest place a bot can stand.
				if (!ToNavmesh(Goal, FVector(300, 300, bLeg ? 4000 : 1500), Goal) || !FindWay(B, From, Goal))
					continue;

				if (B->bPathPartial)
				{
					// Remember the first one that at least leads somewhere.
					if (PartWay.empty())
						PartWay = B->Path;

					continue;
				}

				OtherGoals += bFirst ? 0 : 1;
				B->bSideLeg = Try.Turn != 0.0;

				if (B->bSideLeg)
					B->PathSide = Turn;

				return true;
			}

			B->Path = PartWay;
			B->PathIndex = 0;
			B->bPathPartial = !PartWay.empty();

			if (PartWay.empty())
				NoWay++;

			return !PartWay.empty();
		}

		// How deep a bot may drop. FISH's rule (28 December): any fall below 20 m with full health, 30 m being deadly in most versions.
		inline double GetSafeDrop(Bot* B)
		{
			static FnCall GetMax("/Script/FortniteGame.FortPawn.GetMaxHealth");
			GetMax.Reset().Call(B->Pawn);
			float Max = GetMax.Get<float>("ReturnValue", 100.f);
			return Max > 1.f && B->Pawn->GetHealth() >= Max - 0.5f ? 1999 : 900;
		}

		// No way to walk: the nearest edge with a safe drop, like a player hopping off a roof.
		inline bool FindLedge(Bot* B, const FVector& Location, const FVector& Destination, float Time)
		{
			constexpr double Feet = 96, StepLength = 100, MinDrop = 130;
			constexpr int Ways = 12, Steps = 12;

			// Without a navmesh there's never a route, and that says nothing about being up on something.
			if (!bHasNavmesh || B->State == EBotState::Fighting || (Time < B->NextLedgeSearch && B->NextLedgeSearch < Time + 10.f))
				return false;

			B->NextLedgeSearch = Time + 3.f;
			const double SafeDrop = GetSafeDrop(B);
			double GoalAngle = std::atan2((double)(Destination.Y - Location.Y), (double)(Destination.X - Location.X));
			double BestCost = 1e18, BestDrop = 0;

			for (int Way = 0; Way < Ways; ++Way)
			{
				double Turn = Way * 6.28318530717959 / Ways;
				double X = std::cos(GoalAngle + Turn), Y = std::sin(GoalAngle + Turn);
				FVector At = Location;

				for (int Step = 1; Step <= Steps; ++Step)
				{
					FVector Next(At.X + X * StepLength, At.Y + Y * StepLength, At.Z);
					FVector From = At, To = Next;
					From.Z += 30; // Over a railing, it jumps those.
					To.Z += 30;

					if (Stuck::Trace(B->Pawn, From, To).bHit)
						break;

					FVector Down = Next;
					Down.Z -= Feet + SafeDrop;
					auto Ground = Stuck::Trace(B->Pawn, Next, Down);

					if (!Ground.bHit) // Too deep.
						break;

					double Drop = Next.Z - Feet - Ground.Where.Z;

					if (Drop < MinDrop) // Still up here: follow the floor.
					{
						At = Next;
						At.Z = Ground.Where.Z + Feet;
						continue;
					}

					if (!Ground.bFloor)
						break;

					double Cost = Step * StepLength + Drop * 0.3 + (1.0 - std::cos(Turn)) * 200.0;

					if (Cost < BestCost)
					{
						BestCost = Cost;
						BestDrop = Drop;
						B->LedgeGoal = FVector(Next.X + X * 80, Next.Y + Y * 80, At.Z);
					}

					break;
				}
			}

			if (BestCost > 1e17)
				return false;

			B->LedgeFromZ = Location.Z;
			B->LedgeUntil = Time + 3.f + (float)(BestCost / 200.0);
			Drops++;

			static int Logged = 0;

			if (Logged++ < 60)
				LOG_INFO(LogBots, "FishBots: {} has no way to walk at {:.0f} {:.0f} {:.0f}, drops off an edge {:.0f} away, {:.0f} down (health {:.0f}, up to {:.0f} allowed).", Stuck::BotName(B),
					(double)Location.X, (double)Location.Y, (double)Location.Z, (double)Dist2D(Location, B->LedgeGoal), BestDrop, B->Pawn->GetHealth(), SafeDrop);

			return true;
		}

		// Without a route nothing else keeps a bot from walking off a cliff. False when the fall there would hurt it.
		inline bool IsGroundBelow(Bot* B, const FVector& Place)
		{
			if (!Stuck::IsWorldLoaded(B))
				return true; // Not known yet.

			FVector Down = Place;
			Down.Z -= 96 + GetSafeDrop(B);
			return Stuck::Trace(B->Pawn, Place, Down).bHit;
		}

		// Without a route: straight at the goal when that's free, else the free direction closest to it.
		inline FVector FreeWay(Bot* B, const FVector& Location, const FVector& Destination, float Time)
		{
			if (Time >= B->DetourUntil || B->DetourUntil > Time + 5.f)
			{
				double GoalAngle = std::atan2((double)(Destination.Y - Location.Y), (double)(Destination.X - Location.X));
				B->DetourUntil = Time + 0.5f;
				B->DetourAngle = GoalAngle;

				for (double Try : { 0.0, 0.7, -0.7, 1.3, -1.3, 2.0, -2.0, 2.7, -2.7 })
				{
					double Turn = B->PathSide < 0.0 ? -Try : Try; // The side it took last time first.
					double Angle = GoalAngle + Turn;
					FVector Ahead(Location.X + std::cos(Angle) * 250.0, Location.Y + std::sin(Angle) * 250.0, Location.Z);
					auto Hit = Stuck::Trace(B->Pawn, Location, Ahead);
					auto Wall = Hit.bHit && Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

					if (Hit.bHit && !Hit.bFloor && !(Wall && Net26::IsRealDoor(Wall)))
						continue;

					if (!Hit.bHit && !IsGroundBelow(B, Ahead))
						continue;

					B->DetourAngle = Angle;

					if (Turn != 0.0)
					{
						B->PathSide = Turn;
						B->DetourUntil = Time + 1.5f; // Keeps going that way, or it turns back into the wall at once.
					}

					break;
				}
			}

			return FVector(Location.X + std::cos(B->DetourAngle) * 300.0, Location.Y + std::sin(B->DetourAngle) * 300.0, Location.Z);
		}

		// Where to walk right now to get to Destination. Sets B->bPathEnded when the way ends before it.
		inline FVector Steer(Bot* B, const FVector& Location, const FVector& Destination, float Time)
		{
			B->bPathEnded = false;

			if (B->LedgeUntil >= 0.f)
			{
				bool bDown = Location.Z < B->LedgeFromZ - 100;

				if (!bDown && Time < B->LedgeUntil && B->LedgeUntil < Time + 20.f && B->State != EBotState::Fighting && Dist2D(Location, B->LedgeGoal) > 30)
					return B->LedgeGoal;

				DropsDone += bDown ? 1 : 0;
				B->LedgeUntil = -1.f;
				B->PathTime = -100.f;
			}

			if (Dist2D(Location, Destination) < 150)
				return Destination;

			bool bDone = B->PathIndex >= B->Path.size();
			bool bMoved = Dist2D(Destination, B->PathGoal) > 200;
			float Age = Time - B->PathTime;

			// A way around is walked to its end: from halfway the other side can look better, and back again.
			if (Age < 0.f || Age > (B->bSideLeg ? 20.f : 5.f) || (Age > 1.f && (bDone || bMoved)))
			{
				B->PathTime = Time;
				B->PathGoal = Destination;
				Paths++;

				if (!FindPath(B, Location, Destination))
					PathsFailed++;
				else if (B->bPathPartial)
					PathsPartial++;

				if (DropBadWay(B, Location))
					return B->Path.front(); // One more step this way, then towards its new goal.
			}

			while (B->PathIndex < B->Path.size() && Dist2D(Location, B->Path[B->PathIndex]) < 60)
				B->PathIndex++;

			if (B->PathIndex < B->Path.size())
				return B->Path[B->PathIndex];

			// Nowhere further on foot.
			if ((B->Path.empty() || B->bPathPartial) && FindLedge(B, Location, Destination, Time))
				return B->LedgeGoal;

			B->bPathEnded = !B->Path.empty() && B->bPathPartial;
			return B->Path.empty() ? FreeWay(B, Location, Destination, Time) : Destination;
		}

		// True when there is a door right in front of the bot (it is opened if it was closed).
		inline bool OpenDoorAhead(Bot* B, const FVector& Direction)
		{
			auto Location = B->Pawn->GetActorLocation();
			FVector Ahead(Location.X + Direction.X * 200.0, Location.Y + Direction.Y * 200.0, Location.Z);
			auto Hit = Stuck::Trace(B->Pawn, Location, Ahead);
			auto Wall = Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

			if (!Wall || !Net26::IsRealDoor(Wall) || !Net26::SetDoorOpen(Wall, 1, "bot", B->Pawn))
				return false;

			DoorsOpened++;
			return true;
		}

		// Called at every decision of a bot on the ground, whoever drives it.
		inline void WatchDoors(Bot* B)
		{
			auto Location = B->Pawn->GetActorLocation();
			double Moved = Dist2D(Location, B->DoorCheckLocation);
			B->DoorCheckLocation = Location;

			if (!HasServerFixes() || B->bFiring || Moved > 40 || Native::GetMovementMode(B->Pawn) != 1)
				return;

			double Yaw = Stuck::BodyYaw(B->Pawn);

			// Straight ahead first, then to both sides: bots also push against a door at an angle.
			for (double Side : { 0.0, 40.0, -40.0 })
			{
				double Angle = (Yaw + Side) * 3.14159265358979 / 180.0;
				FVector Ahead(Location.X + std::cos(Angle) * 130.0, Location.Y + std::sin(Angle) * 130.0, Location.Z);
				auto Hit = Stuck::Trace(B->Pawn, Location, Ahead);
				auto Wall = Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

				if (!Wall || !Net26::IsRealDoor(Wall))
					continue;

				static int Logged = 0;
				int OpenOffset = Wall->GetOffset("bDoorOpen", false);

				if (OpenOffset == -1)
					continue;

				if (!Wall->ReadBitfieldValue(OpenOffset, GetFieldMask(Wall->GetProperty("bDoorOpen", false))))
				{
					if (Net26::SetDoorOpen(Wall, 1, "bot", B->Pawn))
						DoorsOpened++;

					if (Logged++ < 40)
						LOG_INFO(LogBots, "FishBots: {} opens {} (driven by {}).", Stuck::BotName(B), Wall->GetName(), B->bNative && !B->bTreePaused ? "Fortnite's AI" : "our brain");
				}

				return;
			}
		}

		// While our brain drives, the AI controller must not turn the view back to the pawn's own direction every tick, or
		// keep looking at what Fortnite's AI was looking at.
		inline void TakeView(Bot* B)
		{
			if (B->bViewOurs || !HasServerFixes() || !Native::IsAIController(B->Controller))
				return;

			static FnCall ClearFocus("/Script/AIModule.AIController.K2_ClearFocus");
			static int Offset = B->Controller->GetOffset("bSetControlRotationFromPawnOrientation", false);

			B->bViewOurs = true;

			if (ClearFocus.IsValid())
				ClearFocus.Reset().Call(B->Controller);

			if (Offset != -1)
			{
				static auto Mask = GetFieldMask(B->Controller->GetProperty("bSetControlRotationFromPawnOrientation", false));
				B->bViewFollowedPawn = B->Controller->ReadBitfieldValue(Offset, Mask);
				B->Controller->SetBitfieldValue(Offset, Mask, false);
			}

			static bool bLogged = false;

			if (!bLogged)
			{
				bLogged = true;
				LOG_INFO(LogBots, "FishBots: our brain has the view now (setting found: {}, the controller followed the pawn before: {}).", Offset != -1, B->bViewFollowedPawn);
			}
		}

		inline void GiveViewBack(Bot* B)
		{
			if (!B->bViewOurs)
				return;

			B->bViewOurs = false;
			B->Mind.bAimInitialised = false;
			int Offset = B->Controller ? B->Controller->GetOffset("bSetControlRotationFromPawnOrientation", false) : -1;

			if (Offset != -1 && B->bViewFollowedPawn)
				B->Controller->SetBitfieldValue(Offset, GetFieldMask(B->Controller->GetProperty("bSetControlRotationFromPawnOrientation", false)), true);
		}

		// Called every frame while the bot walks somewhere without fighting.
		inline void Look(Bot* B, const FVector& Direction, float Time)
		{
			if (Time >= B->NextGlanceTime || B->NextGlanceTime > Time + 10.f)
			{
				float Side = RandomRange(0.f, 1.f) < 0.5f ? -1.f : 1.f;

				// The body turns with the view, so a wide glance makes a bot walk sideways. Players rarely do that.
				if (RandomRange(0.f, 1.f) < 0.85f)
				{
					B->GlanceYaw = RandomRange(-8.f, 8.f);
					B->NextGlanceTime = Time + RandomRange(1.f, 3.f);
				}
				else
				{
					B->GlanceYaw = Side * RandomRange(15.f, 30.f);
					B->NextGlanceTime = Time + RandomRange(0.4f, 0.8f);
				}

				B->GlancePitch = RandomRange(-12.f, 6.f);
			}

			auto Ahead = LookAt(FVector(0, 0, 0), Direction);
			bool bLookAt = Time < B->LookAtUntil && B->LookAtUntil < Time + 5.f;

			// Over the shoulder at most: the body turns with the view, so looking further back means walking backwards.
			float Side = bLookAt ? (std::clamp)(Brain::NormalizeAngle(B->LookAtYaw - (float)Ahead.Yaw), -70.f, 70.f) : B->GlanceYaw;
			Brain::TurnTowards(B, (float)Ahead.Yaw + Side, B->GlancePitch, Time);
		}

		// The way it wants to go is behind it: turn first, then walk.
		inline bool MustTurnFirst(Bot* B, const FVector& Direction)
		{
			return B->bViewOurs && B->Mind.bAimInitialised
				&& std::abs(Brain::NormalizeAngle((float)LookAt(FVector(0, 0, 0), Direction).Yaw - B->Mind.AimYaw)) > 110.f;
		}

		inline void LogSummary()
		{
			if (Paths > 0)
				LOG_INFO(LogBots, "FishBots paths: {} searched, {} only part of the way, {} not found, {} doors opened. Failed: {} with no walkable map at the bot, {} with no way. {} legs went around, {} drops off an edge, {} got down.",
					Paths, PathsPartial, PathsFailed, DoorsOpened, NoMapHere, NoWay, OtherGoals, Drops, DropsDone);

			Paths = PathsPartial = PathsFailed = DoorsOpened = 0;
			NoMapHere = NoWay = OtherGoals = Drops = DropsDone = 0;

			if (BadWaysDropped + BadWaysTaken > 0)
				LOG_INFO(LogBots, "FishBots: {} ways past known bad places dropped, {} taken anyway ({} places marked).", BadWaysDropped, BadWaysTaken, BadMarked);

			BadWaysDropped = BadWaysTaken = 0;
			BadSpots::Save();
		}
	}
}
