#pragma once

// How bots driven by our brain find their way and look around on 26.x:
//
//   - Steer: walks along a path on the bots' navmesh (ai26.h) instead of straight at the goal, so bots go around walls.
//   - OpenDoorAhead: opens a closed door the bot is standing at.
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

		// Fills B->Path. False when there is no navmesh or no way at all.
		inline bool FindPath(Bot* B, const FVector& Location, const FVector& Destination)
		{
			static FnCall Project("/Script/NavigationSystem.NavigationSystemV1.K2_ProjectPointToNavigation");
			static FnCall Find("/Script/NavigationSystem.NavigationSystemV1.FindPathToLocationSynchronously");

			B->Path.clear();
			B->PathIndex = 0;
			B->bPathPartial = false;

			if (!GetLibrary() || !Find.IsValid())
				return false;

			FVector Goal = Destination;
			double Distance = Dist2D(Location, Destination);
			bool bLeg = Distance > MaxPathDistance;

			if (bLeg)
			{
				Goal.X = Location.X + (Destination.X - Location.X) / Distance * MaxPathDistance;
				Goal.Y = Location.Y + (Destination.Y - Location.Y) / Distance * MaxPathDistance;
			}

			// Roam goals and legs have a made-up height: use the nearest place a bot can stand.
			if (Project.IsValid())
			{
				Project.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("Point", Goal).Set("QueryExtent", FVector(300, 300, bLeg ? 4000 : 1500)).Call(GetLibrary());

				if (Project.Get<bool>("ReturnValue", false))
					Goal = Project.Get<FVector>("ProjectedLocation", Goal);
			}

			Find.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("PathStart", Location).Set("PathEnd", Goal)
				.Set<AActor*>("PathfindingContext", B->Pawn).Call(GetLibrary());

			auto Path = Find.Get<UObject*>("ReturnValue", nullptr);
			static int PointsOffset = Path ? Path->GetOffset("PathPoints", false) : -1;

			if (!Path || PointsOffset == -1)
				return false;

			auto& Points = Path->Get<TArray<FVector>>(PointsOffset);

			if (Points.Num() < 2)
				return false;

			for (int i = 1; i < Points.Num(); ++i) // The first point is where the bot stands.
				B->Path.push_back(Points.at(i));

			static FnCall Partial("/Script/NavigationSystem.NavigationPath.IsPartial");

			if (!bLeg && Partial.IsValid())
			{
				Partial.Reset().Call(Path);
				B->bPathPartial = Partial.Get<bool>("ReturnValue", false);
			}

			return true;
		}

		inline int Paths = 0, PathsPartial = 0, PathsFailed = 0, DoorsOpened = 0;

		// Where to walk right now to get to Destination. Sets B->bPathEnded when the way ends before it.
		inline FVector Steer(Bot* B, const FVector& Location, const FVector& Destination, float Time)
		{
			B->bPathEnded = false;

			if (Dist2D(Location, Destination) < 150)
				return Destination;

			bool bDone = B->PathIndex >= B->Path.size();
			bool bMoved = Dist2D(Destination, B->PathGoal) > 200;
			float Age = Time - B->PathTime;

			if (Age < 0.f || Age > 5.f || (Age > 1.f && (bDone || bMoved)))
			{
				B->PathTime = Time;
				B->PathGoal = Destination;
				Paths++;

				if (!FindPath(B, Location, Destination))
					PathsFailed++;
				else if (B->bPathPartial)
					PathsPartial++;
			}

			while (B->PathIndex < B->Path.size() && Dist2D(Location, B->Path[B->PathIndex]) < 60)
				B->PathIndex++;

			if (B->PathIndex < B->Path.size())
				return B->Path[B->PathIndex];

			B->bPathEnded = !B->Path.empty() && B->bPathPartial;
			return Destination;
		}

		// True when there is a door right in front of the bot (it is opened if it was closed).
		inline bool OpenDoorAhead(Bot* B, const FVector& Direction)
		{
			auto Location = B->Pawn->GetActorLocation();
			FVector Ahead(Location.X + Direction.X * 200.0, Location.Y + Direction.Y * 200.0, Location.Z);
			auto Hit = Stuck::Trace(B->Pawn, Location, Ahead);
			auto Wall = Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

			if (!Wall || !Net26::GetDoorComponent(Wall) || !Net26::SetDoorOpen(Wall, 1, "bot", B->Pawn))
				return false;

			DoorsOpened++;
			return true;
		}

		// While our brain drives, the AI controller must not turn the view back to the pawn's own direction every tick, or
		// keep looking at what Fortnite's AI was looking at.
		inline void TakeView(Bot* B)
		{
			if (B->bViewOurs || Fortnite_Version < 26 || !Native::IsAIController(B->Controller))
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
				float Kind = RandomRange(0.f, 1.f), Side = RandomRange(0.f, 1.f) < 0.5f ? -1.f : 1.f;

				if (Kind < 0.55f) // Mostly ahead, never perfectly still.
				{
					B->GlanceYaw = RandomRange(-10.f, 10.f);
					B->NextGlanceTime = Time + RandomRange(0.8f, 2.5f);
				}
				else if (Kind < 0.88f)
				{
					B->GlanceYaw = Side * RandomRange(25.f, 65.f);
					B->NextGlanceTime = Time + RandomRange(0.5f, 1.4f);
				}
				else // A quick look over the shoulder.
				{
					B->GlanceYaw = Side * RandomRange(90.f, 140.f);
					B->NextGlanceTime = Time + RandomRange(0.4f, 0.8f);
				}

				B->GlancePitch = RandomRange(-12.f, 6.f);
			}

			auto Ahead = LookAt(FVector(0, 0, 0), Direction);
			Brain::TurnTowards(B, (float)Ahead.Yaw + B->GlanceYaw, B->GlancePitch, Time);
		}

		inline void LogSummary()
		{
			if (Paths > 0)
				LOG_INFO(LogBots, "FishBots paths: {} searched, {} only part of the way, {} not found, {} doors opened.", Paths, PathsPartial, PathsFailed, DoorsOpened);

			Paths = PathsPartial = PathsFailed = DoorsOpened = 0;
		}
	}
}
