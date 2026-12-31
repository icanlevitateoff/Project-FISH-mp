#pragma once

// 11.50: lets the game's own bots walk. They stand on the navmesh and their orders are accepted, but the game never turns an order into
// steps: a path ends in the same frame, or counts as moving while the body stands still. Moving the body directly works (28 December).
//
// So we take each path the game makes for a bot (the bot class's own RequestMove) and steer the body along it. A bot without orders
// walks to a place nearby, or towards the next circle, on a path from the game's own path finding. Bots that jump from the bus fly to a
// building instead of falling straight down. Log lines start with "Walk11:". -nobotwalk turns it off.

#include "reboot.h"
#include "Actor.h"
#include "ActorComponent.h"
#include "badspots.h"
#include "BuildingContainer.h"
#include "BuildingSMActor.h"
#include "fishbots.h"
#include "fishbots_stuck.h"
#include "nav11.h"
#include "net26.h"
#include "testmode.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <unordered_map>
#include <vector>

namespace Walk11
{
	struct FWalker
	{
		int Index = -1;
		std::vector<FVector> Points;
		size_t Next = 0;
		bool bFromGame = false, bLooks = false;
		float RestUntil = 0.f, CheckAt = 0.f, TakenAt = 0.f;
		int Stuck = 0;
		FVector LastPlace;
		bool bDrops = false;
		FVector DropGoal;
		bool bInMatch = false;
		bool bOurs = false; // It goes where fight11.h sends it, whatever the game says.
		bool bAway = false; // It fights: don't touch it.
		int Fails = 0;      // Ways that led nowhere since it last arrived somewhere.
		int Swings = 0;     // At what stands in its way.
		double Height = 0;       // It stays at this height ...
		float HeightSince = 0.f; // ... since then. Tells a bot that swims from one that falls.
		int NoWays = 0;     // Times nothing led anywhere at all.
		FVector Origin;     // Where it was when it last got 10 m away from somewhere.
		float OriginSince = 0.f;
		FVector LongPlace;  // Where it was a few seconds ago ...
		float LongAt = 0.f; // ... and when to look again.
		float OutAngle = -1.f; // The way out it has settled on ...
		bool bBreaks = false;  // ... and whether it could break something there.
		const char* Doing = "nothing yet"; // For the log.
	};

	struct FState
	{
		std::map<AActor*, FWalker> Walkers;
		std::vector<std::pair<AController*, int>> Bots; // and their object index
		float NextList = 0.f, NextLog = 0.f;
		int Avoided = 0; // Ways through places where bots got stuck in earlier matches.
		int Requests = 0, Unread = 0, FromGame = 0, FromUs = 0, NoPath = 0, Finished = 0, GaveUp = 0, Swings = 0, Escapes = 0, Broken = 0;
		std::unordered_map<int, std::pair<AActor*, float>> Taken; // What bots' swings did to a building so far, by its number.
		std::vector<FVector> Buildings; // Places of containers, where bots land.
		bool bBuildingsListed = false;
	};

	inline FState State;
	inline bool bHooked = false;

	inline void* (*RequestMoveOriginal)(UObject*, void*, void*, void*);

	inline bool IsPlace(const FVector& Place)
	{
		return std::isfinite(Place.X) && std::isfinite(Place.Y) && std::isfinite(Place.Z) && std::abs(Place.X) < 500000 && std::abs(Place.Y) < 500000 && std::abs(Place.Z) < 200000;
	}

	// The points of a path the game made. Their list's place in the object isn't known, but the first point is where the bot stands.
	inline std::vector<FVector> ReadPath(void* Path, const FVector& From)
	{
		constexpr int PointSize = 0x20, Searched = 0x100; // FNavPathPoint: a place, its polygon, a link and flags
		std::vector<FVector> Points;

		if (!Path || IsBadReadPtr(Path, Searched))
			return Points;

		for (int Offset = 8; Offset + 16 <= Searched; Offset += 8)
		{
			auto Data = *(uint8**)((uint8*)Path + Offset);
			int Num = *(int*)((uint8*)Path + Offset + 8), Max = *(int*)((uint8*)Path + Offset + 12);

			if (Num < 2 || Num > 500 || Max < Num || Max > 1000 || IsBadReadPtr(Data, Num * PointSize) || !IsPlace(*(FVector*)Data) || FishBots::Dist2D(*(FVector*)Data, From) > 300)
				continue;

			for (int i = 0; i < Num && IsPlace(*(FVector*)(Data + i * PointSize)); ++i)
				Points.push_back(*(FVector*)(Data + i * PointSize));

			if ((int)Points.size() == Num)
				return Points;

			Points.clear();
		}

		return Points;
	}

	inline void Take(AController* Controller, FWalker& Walker, std::vector<FVector>&& Points, bool bFromGame, float Time)
	{
		Walker.Points = std::move(Points);
		Walker.Next = 1; // The first one is where it stands.
		Walker.bFromGame = bFromGame;
		Walker.TakenAt = Time;
		auto Place = Controller->GetPawn()->GetActorLocation();
		Walker.LongPlace = Place;
		Walker.LongAt = Time + 8.f;

		// The game can send a new order every few seconds. A bot before a wall of sandbags forgot each time that it was stuck, and never
		// got to hitting it (11.50, 30 December).
		if (Walker.Stuck > 0 && FishBots::Dist2D(Place, Walker.LastPlace) < 60)
			return;

		Walker.CheckAt = Time + 2.f;
		Walker.LastPlace = Place;
		Walker.Stuck = 0;
	}

	inline FWalker& GetWalker(AController* Controller)
	{
		auto& Walker = State.Walkers[Controller];

		if (Walker.Index != Controller->InternalIndex)
		{
			Walker = {};
			Walker.Index = Controller->InternalIndex;
		}

		return Walker;
	}

	inline void OnRequest(UObject* Follower, void* Path)
	{
		auto Controller = (AController*)Cast<AFortAthenaAIBotController>(((UActorComponent*)Follower)->GetOwner());
		auto Pawn = Controller ? Controller->GetPawn() : nullptr;

		if (!Pawn)
			return;

		auto Points = ReadPath(Path, Pawn->GetActorLocation());
		bool bRead = !Points.empty();

		if (++State.Requests <= 5)
		{
			LOG_INFO(LogAI, "Walk11: the game sends {} {:.0f} away, {} points; {}.", Controller->GetName(), bRead ? FishBots::Dist2D(Points.front(), Points.back()) : -1.0, Points.size(), Nav11::DescribeWalking(Controller));
		}

		if (!bRead)
		{
			++State.Unread;
			return;
		}

		auto& Walker = GetWalker(Controller);
		float Time = FishBots::Now();

		if (Walker.bOurs || Walker.bAway)
			return;

		// Its orders don't get this bot anywhere, so it goes where we send it until it's out of there.
		if (Walker.bInMatch && Walker.Fails >= 2 && Time - Walker.OriginSince > 30.f)
			return;

		// The same order comes again and again, because the game thinks each one has failed.
		if (Walker.bFromGame && Walker.Next < Walker.Points.size() && (Time < Walker.TakenAt + 1.f || FishBots::Dist2D(Walker.Points.back(), Points.back()) < 300))
			return;

		++State.FromGame;
		Take(Controller, Walker, std::move(Points), true, Time);
	}

	inline void* RequestMoveHook(UObject* Follower, void* OutRequest, void* Request, void* PathPointer)
	{
		struct FCall { UObject* Follower; void* Path; } Call{ Follower, PathPointer ? *(void**)PathPointer : nullptr }; // Read first: the game lets go of the path.
		void* Address = nullptr;
		static int Failed = 0;

		if (Failed < 3 && !FishBots::RunGuarded([](void* Context) { auto Call = (FCall*)Context; OnRequest(Call->Follower, Call->Path); }, &Call, &Address))
		{
			++Failed;
			LOG_ERROR(LogAI, "Walk11: caught a crash while reading an order, at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}

		return RequestMoveOriginal(Follower, OutRequest, Request, PathPointer);
	}

	inline void Hook(AController* Controller)
	{
		if (bHooked)
			return;

		auto Follower = Nav11::ReadObject(Controller, "PathFollowingComponent");

		if (!Follower)
			return;

		bHooked = true;
		uint64 Known = 0;

		// It must be one of this object's own functions (number 126 on 11.50, 129 on 12.61), or the address is another class's.
		for (auto& [Version, Rva] : std::vector<std::pair<double, uint64>>{ { 11.50, 0x155E350 }, { 12.00, 0x171CC80 }, { 12.61, 0x189D2D0 } })
		{
			auto Address = RvaOnBuild(Version, Rva);

			for (int i = 60; i < 150 && Address && !Known; ++i)
			{
				if ((uint64)Follower->VFTable[i] == Address)
					Known = Address;
			}
		}

		if (!Known)
		{
			LOG_WARN(LogAI, "Walk11: {} doesn't take orders where we expected, so bots only walk where we send them.", Follower->ClassPrivate->GetName());
			return;
		}

		Hooking::MinHook::Hook((PVOID)Known, (PVOID)RequestMoveHook, (PVOID*)&RequestMoveOriginal, "Walk11 RequestMove");
	}

	inline bool FindPath(AController* Controller, const FVector& Goal, std::vector<FVector>& Out)
	{
		static FishBots::FnCall Call("/Script/NavigationSystem.NavigationSystemV1.FindPathToLocationSynchronously");
		auto System = Nav11::GetSystem();

		if (Nav11::State.bBlind) // Straight there, breaking what's in the way.
		{
			auto Place = Controller->GetPawn()->GetActorLocation();
			double Distance = FishBots::Dist2D(Place, Goal);

			if (Distance > 6000 || std::abs((double)(Goal.Z - Place.Z)) > 250 + Distance * 0.6)
				return false;

			Out = { FVector(Place.X, Place.Y, Place.Z - 96), Goal }; // from its feet to the ground there
			return true;
		}

		if (!System || !Call.IsValid())
			return false;

		Call.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("PathStart", Controller->GetPawn()->GetActorLocation()).Set("PathEnd", Goal).Set<AActor*>("PathfindingContext", Controller).Call(System);
		auto Path = Call.Get<UObject*>("ReturnValue", nullptr);

		if (!Path)
			return false;

		static int Offset = Path->GetOffset("PathPoints", false);

		if (Offset == -1)
			return false;

		auto& Points = Path->Get<TArray<FVector>>(Offset);

		for (int i = 0; i < Points.Num(); ++i)
			Out.push_back(Points.at(i));

		return Out.size() >= 2;
	}

	// Somewhere to go for a bot without orders: into the next circle, or just nearby.
	inline bool PickGoal(AController* Controller, bool bInMatch, int Fails, FVector& Out)
	{
		static FishBots::FnCall Project("/Script/NavigationSystem.NavigationSystemV1.K2_ProjectPointToNavigation");
		auto System = Nav11::GetSystem();

		if (!Nav11::State.bBlind && (!System || !Project.IsValid()))
			return false;

		auto Place = Controller->GetPawn()->GetActorLocation();
		FVector Center;
		float Radius = 0.f;
		float Angle = FishBots::RandomRange(0.f, 6.283f), Length = bInMatch ? FishBots::RandomRange(1500.f, 5000.f) : FishBots::RandomRange(400.f, 1800.f);
		auto Try = Place;

		if (bInMatch && FishBots::GetSafeZone(Center, Radius) && FishBots::Dist2D(Place, Center) > Radius * 0.9)
		{
			// Most deaths without an attacker came in the storm, after hundreds of tries at the same water or cliff (28 December). So each
			// failed try looks further to the sides, and less far.
			float Spread = (std::min)(0.5f + 0.4f * Fails, 2.6f);
			Angle = (float)std::atan2(Center.Y - Place.Y, Center.X - Place.X) + FishBots::RandomRange(-Spread, Spread);
			Length = (std::min)(5000.f / (1.f + 0.4f * (std::min)(Fails, 5)), (float)FishBots::Dist2D(Place, Center));
		}

		if (Nav11::State.bBlind)
			Length = (std::min)(Length, 2000.f);

		Try.X += std::cos(Angle) * Length;
		Try.Y += std::sin(Angle) * Length;

		if (Nav11::State.bBlind)
		{
			FVector From = Try, To = Try;
			From.Z += 1500;
			To.Z -= 1500;
			auto Hit = FishBots::Stuck::Trace(Controller->GetPawn(), From, To);

			if (Hit.bHit)
				Out = Hit.Where;

			return Hit.bHit;
		}

		Project.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("Point", Try).Set("QueryExtent", FVector(300, 300, 3000)).Call(System);

		if (!Project.Get<bool>("ReturnValue", false))
			return false;

		Out = Project.Get<FVector>("ProjectedLocation", FVector());
		return true;
	}

	// The nearest ground it can walk on, for a bot that swims or stands where the navmesh isn't, like on a roof. Straight there, no path.
	inline bool FindGroundNear(AController* Controller, FWalker& Walker, std::vector<FVector>& Out)
	{
		static FishBots::FnCall Project("/Script/NavigationSystem.NavigationSystemV1.K2_ProjectPointToNavigation");
		auto System = Nav11::GetSystem();
		auto Pawn = Controller->GetPawn();
		auto Place = Pawn->GetActorLocation();
		constexpr double Lengths[] = { 500, 900, 1500, 2500, 4000, 6000 };
		int Fails = Walker.Fails;

		// Always the same way, or it breaks one wall after another around it and goes through none of the holes (12.61, 31 December).
		if (Walker.OutAngle < 0.f)
			Walker.OutAngle = FishBots::RandomRange(0.f, 6.283f);

		// The nearest one may be what it can't reach: after failed tries start further away.
		for (size_t l = (size_t)(Fails / 2) % 4; l < std::size(Lengths); ++l)
		{
			for (int i = 0; i < 12; ++i)
			{
				float Angle = Walker.OutAngle + (i % 2 ? 1 : -1) * ((i + 1) / 2) * 6.283f / 12; // straight on, then a little to each side
				FVector From(Place.X + std::cos(Angle) * Lengths[l], Place.Y + std::sin(Angle) * Lengths[l], Place.Z + 1200);
				FVector To(From.X, From.Y, Place.Z - 3000);
				auto Hit = FishBots::Stuck::Trace(Pawn, From, To);
				bool bSwims = FishBots::Native::GetMovementMode(Pawn) != 1;

				// Not the bottom of the water, and not what it can't climb.
				if (!Hit.bHit || !Hit.bFloor || Hit.Where.Z > Place.Z + 100 + Lengths[l] * 0.6 || bSwims && Hit.Where.Z < Place.Z - 70)
					continue;

				// After many failed ways any ground will do: a bot in the water found none 17 times (11.50, 31 December).
				if (!Nav11::State.bBlind && Fails < 10 && System && Project.IsValid())
				{
					Project.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("Point", Hit.Where).Set("QueryExtent", FVector(150, 150, 150)).Call(System);

					if (!Project.Get<bool>("ReturnValue", false))
						continue;
				}

				Out = { FVector(Place.X, Place.Y, Place.Z - 96), Hit.Where };
				static FLogBudget Budget{ 30 };

				if (Budget.Take())
					LOG_INFO(LogAI, "Walk11: {} (movement {}, {} failed ways) goes straight to {} {:.0f} away, {:.0f} higher.", Controller->GetName(), (int)FishBots::Native::GetMovementMode(Pawn), Fails,
						Hit.Name, Lengths[l], (double)(Hit.Where.Z - Place.Z));

				return true;
			}
		}

		return false;
	}

	// What stands between a bot and the next point of its way. Half of the stuck bots (11.50, 30 December) jumped on the spot before the
	// first point, with nothing there that Smash could break.
	inline std::string DescribeWay(APawn* Pawn, const FWalker& Walker)
	{
		if (!Pawn || Walker.Next >= Walker.Points.size())
			return "";

		auto Place = Pawn->GetActorLocation();
		auto& Point = Walker.Points[Walker.Next];
		double Away = (std::max)(1.0, (double)FishBots::Dist2D(Place, Point));
		auto Text = std::format(", next point {:.0f} away and {:.0f} higher", Away, Point.Z - Place.Z);

		for (double Height : { 60.0, 0.0, -60.0 })
		{
			FVector From(Place.X, Place.Y, Place.Z + Height), To(Place.X + (Point.X - Place.X) / Away * 160, Place.Y + (Point.Y - Place.Y) / Away * 160, Place.Z + Height);
			auto Hit = FishBots::Stuck::Trace(Pawn, From, To);

			if (!Hit.bHit)
				continue;

			auto Owner = Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;
			Text += std::format(", at {:.0f} {}{}", Height, Owner ? ((UObject*)Owner->ClassPrivate)->GetName() : "something", Hit.bFloor ? " (floor)" : "");
		}

		return Text;
	}

	inline std::string Describe(void* Controller)
	{
		auto Found = State.Walkers.find((AActor*)Controller);

		if (Found == State.Walkers.end())
			return "";

		auto& Walker = Found->second;
		auto Pawn = ((AController*)Controller)->GetPawn();
		return std::format(" (movement {}, {}, point {} of {}, {} failed ways, {} times no way at all{}{}{}{})", Pawn ? (int)FishBots::Native::GetMovementMode(Pawn) : -1, Walker.Doing, Walker.Next,
			Walker.Points.size(), Walker.Fails, Walker.NoWays, Walker.bDrops ? ", dropping" : "", Walker.bOurs ? ", after loot" : "", Walker.bAway ? ", fighting" : "", DescribeWay(Pawn, Walker));
	}

	// A bot jumps from the bus. Without a place of its own it gets a building within reach.
	inline void StartDrop(AController* Controller, const FVector& From, const FVector* Goal)
	{
		if (AI26::HasFlag("-nobotwalk"))
			return;

		if (!State.bBuildingsListed)
		{
			State.bBuildingsListed = true;
			auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());

			for (int i = 0; i < Containers.Num(); ++i)
			{
				if (Containers.at(i))
					State.Buildings.push_back(Containers.at(i)->GetActorLocation());
			}

			Containers.Free();
			LOG_INFO(LogAI, "Walk11: {} containers to land near.", State.Buildings.size());
		}

		auto& Walker = GetWalker(Controller);
		Walker.Points.clear();
		Walker.bDrops = true;
		Walker.Height = From.Z;
		Walker.HeightSince = FishBots::Now();
		Walker.DropGoal = Goal ? *Goal : From;

		for (int i = 0; !Goal && i < 300 && !State.Buildings.empty(); ++i)
		{
			auto& Place = State.Buildings[(size_t)FishBots::RandomRange(0.f, State.Buildings.size() - 0.01f) % State.Buildings.size()];

			if (FishBots::Dist2D(Place, From) < 50000)
			{
				Walker.DropGoal = Place;
				Walker.DropGoal.X += FishBots::RandomRange(-800.f, 800.f);
				Walker.DropGoal.Y += FishBots::RandomRange(-800.f, 800.f);
				break;
			}
		}
	}

	inline void Fly(AController* Controller, APawn* Pawn, FWalker& Walker)
	{
		auto Velocity = FishBots::Native::GetVelocityPtr(Pawn);

		if (!Velocity)
			return;

		constexpr double MaxSpeed = 3000;
		auto Place = Pawn->GetActorLocation();
		double Distance = FishBots::Dist2D(Place, Walker.DropGoal), Height = (std::max)((double)(Place.Z - Walker.DropGoal.Z), 300.0);
		double Speed = Distance < 200 ? 0 : (std::min)(MaxSpeed, Distance / (Height / (std::max)(-(double)Velocity->Z, 600.0)) * 1.2);

		Velocity->X = Distance < 1 ? 0 : (Walker.DropGoal.X - Place.X) / Distance * Speed;
		Velocity->Y = Distance < 1 ? 0 : (Walker.DropGoal.Y - Place.Y) / Distance * Speed;
	}

	// Look where it walks, unless the game has it look at someone.
	inline void Look(AController* Controller, FWalker& Walker, const FVector* Ahead)
	{
		static FishBots::FnCall GetFocus("/Script/AIModule.AIController.GetFocusActor"), SetPoint("/Script/AIModule.AIController.K2_SetFocalPoint"), Clear("/Script/AIModule.AIController.K2_ClearFocus");

		if (!GetFocus.IsValid() || !SetPoint.IsValid() || !Clear.IsValid())
			return;

		GetFocus.Reset().Call(Controller);

		if (GetFocus.Get<AActor*>("ReturnValue", nullptr))
		{
			Walker.bLooks = false;
			return;
		}

		if (Ahead)
			SetPoint.Reset().Set("FP", *Ahead).Call(Controller);
		else if (Walker.bLooks)
			Clear.Reset().Call(Controller);

		Walker.bLooks = Ahead != nullptr;
	}

	// Chests, ammo boxes and the like get opened. Fridges and shelves are containers too, and one kept a bot in a corner until it died
	// (11.50, 30 December).
	inline bool IsForLoot(AActor* Actor)
	{
		if (!Cast<ABuildingContainer>(Actor) || ((ABuildingContainer*)Actor)->IsAlreadySearched())
			return false;

		auto Name = ((UObject*)Actor->ClassPrivate)->GetName();
		return Name.contains("Tiered_") || Name.contains("Chest") || Name.contains("Ammo");
	}

	// Breaks the wall, fence or tree in front of a bot, like a pickaxe would. False when there is nothing to break.
	inline bool Smash(AController* Controller, APawn* Pawn, const FVector& Direction)
	{
		static FishBots::FnCall Apply("/Script/Engine.GameplayStatics.ApplyDamage");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__GameplayStatics");

		if (!Apply.IsValid() || !Library)
			return false;

		for (double Height : { 20.0, -50.0 })
		{
			auto From = Pawn->GetActorLocation();
			From.Z += Height;
			FVector To(From.X + Direction.X * 160, From.Y + Direction.Y * 160, From.Z);
			auto Hit = FishBots::Stuck::Trace(Pawn, From, To);
			auto Owner = Hit.bHit && !Hit.bFloor && Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

			if (!Owner || Owner->IsActorBeingDestroyed() || !Cast<ABuildingSMActor>(Owner) || IsForLoot(Owner) || ((ABuildingSMActor*)Owner)->IsDestroyed())
				continue;

			static int BreakableOffset = Owner->GetOffset("bCanBeDamaged", false);
			static auto BreakableMask = BreakableOffset != -1 ? GetFieldMask(Owner->GetProperty("bCanBeDamaged", false)) : 0;

			if (BreakableOffset != -1 && !Owner->ReadBitfieldValue(BreakableOffset, BreakableMask))
				continue;

			static FLogBudget Budget{ 40 };
			constexpr float Damage = 100.f;
			auto Building = (ABuildingSMActor*)Owner;
			int Index = Owner->InternalIndex;
			float Before = Building->GetHealth();
			++State.Swings;
			Apply.Reset().Set<UObject*>("DamagedActor", Owner).Set("BaseDamage", Damage).Set<UObject*>("EventInstigator", Controller).Set<UObject*>("DamageCauser", Pawn).Call(Library);

			if (!FishBots::IsLive(Owner, Index) || Owner->IsActorBeingDestroyed() || Building->IsDestroyed() || Building->GetHealth() < Before - 1)
				return true;

			// 11.50 ignores that damage: 51 of 95 bots were stuck behind walls they had hit 15 times (30 December). So count the hits here,
			// and take the wall away when they are as many as it can stand.
			auto& Taken = State.Taken[Index];

			if (Taken.first != Owner)
				Taken = { Owner, 0.f };

			Taken.second += Damage;

			if (Taken.second < (std::max)(Before, 200.f))
				return true;

			State.Taken.erase(Index);
			static auto Die = FindObject<UFunction>(L"/Script/FortniteGame.BuildingActor.SilentDie");

			if (!Die)
				return false;

			auto Name = Owner->GetName();
			Net26::WakeForReplication(Owner, "a bot broke it");
			Building->SilentDie();
			++State.Broken;
			bool bGone = !FishBots::IsLive(Owner, Index) || Owner->IsActorBeingDestroyed() || Building->IsDestroyed();

			if (!bGone)
				Building->K2_DestroyActor();

			if (Budget.Take())
				LOG_INFO(LogAI, "Walk11: {} broke {} in its way ({:.0f} health){}.", Controller->GetName(), Name, Before, bGone ? "" : ", which only went away the hard way");

			return true;
		}

		return false;
	}

	// It got nowhere: the same way again if something there breaks, another one if not.
	inline void ChooseWayOut(FWalker& Walker)
	{
		Walker.bBreaks = Walker.Swings > 0;

		if (!Walker.bBreaks && Walker.OutAngle >= 0.f)
			Walker.OutAngle = std::fmod(Walker.OutAngle + 2.4f, 6.283f);
	}

	inline void Stop(AController* Controller, FWalker& Walker, float Time)
	{
		Walker.Points.clear();
		Walker.Next = 0;
		Walker.Swings = 0;
		Walker.Stuck = 0;
		Walker.RestUntil = Time + (Walker.bInMatch && Walker.Fails > 0 || FishBots::IsInStorm(Controller->GetPawn()->GetActorLocation()) ? 0.2f : FishBots::RandomRange(1.f, 5.f));
		Look(Controller, Walker, nullptr);
	}

	inline void Step(AController* Controller, APawn* Pawn, FWalker& Walker, float Time)
	{
		auto Place = Pawn->GetActorLocation();

		while (Walker.Next < Walker.Points.size() && FishBots::Dist2D(Place, Walker.Points[Walker.Next]) < 70)
			++Walker.Next;

		if (Walker.Next >= Walker.Points.size())
		{
			++State.Finished;

			// The end of the path isn't always where it wanted to go: on a cliff or in the water it can be right beside the bot, again and again.
			if (Walker.bInMatch && Time - Walker.OriginSince > 20.f)
				++Walker.Fails;
			else
				Walker.Fails = 0;

			Stop(Controller, Walker, Time);
			return;
		}

		if (Time >= Walker.CheckAt)
		{
			Walker.CheckAt = Time + 1.f;

			if (FishBots::Dist2D(Place, Walker.LastPlace) < 60)
			{
				auto& Point = Walker.Points[Walker.Next];
				double Away = FishBots::Dist2D(Place, Point);

				if (Walker.Stuck >= 1 && Walker.Swings < 15 && Away > 1 && Smash(Controller, Pawn, FVector((Point.X - Place.X) / Away, (Point.Y - Place.Y) / Away, 0)))
					++Walker.Swings;
				else if (++Walker.Stuck >= 4)
				{
					++State.GaveUp;
					ChooseWayOut(Walker);
					BadSpots::Report(FVector(Place.X, Place.Y, Place.Z - 96)); // its feet, because ways run along the floor
					++Walker.Fails;
					Stop(Controller, Walker, Time);
					return;
				}

				FishBots::Native::Jump(Pawn);
			}
			else
				Walker.Stuck = 0;

			Walker.LastPlace = Place;
		}

		// Sliding down the same slope over and over looks like moving.
		if (Time >= Walker.LongAt)
		{
			bool bSame = FishBots::Dist3D(Place, Walker.LongPlace) < 200;
			Walker.LongPlace = Place;
			Walker.LongAt = Time + 8.f;

			if (bSame && Walker.Swings == 0)
			{
				++State.GaveUp;
				ChooseWayOut(Walker);
				BadSpots::Report(FVector(Place.X, Place.Y, Place.Z - 96));
				++Walker.Fails;
				Stop(Controller, Walker, Time);
				return;
			}
		}

		auto& Goal = Walker.Points[Walker.Next];
		double Distance = FishBots::Dist2D(Place, Goal);
		FVector Direction((Goal.X - Place.X) / Distance, (Goal.Y - Place.Y) / Distance, 0);
		FishBots::Native::AddMovementInput(Pawn, Direction);

		FVector Ahead = Place;
		Ahead.X += Direction.X * 1000;
		Ahead.Y += Direction.Y * 1000;
		Look(Controller, Walker, &Ahead);
	}

	struct FTick { float Time; bool bInMatch; bool (*IsOnBus)(AActor*); };

	inline void TickUnguarded(const FTick& Tick)
	{
		float Time = Tick.Time;

		if (Time >= State.NextList)
		{
			State.NextList = Time + 1.f;
			State.Bots.clear();

			for (auto Actor : Nav11::FindActors(L"/Script/FortniteGame.FortAthenaAIBotController"))
			{
				if (Actor && Nav11::IsReady(Actor))
					State.Bots.push_back({ (AController*)Actor, Actor->InternalIndex });
			}

			if (!State.Bots.empty())
				Hook(State.Bots[0].first);
		}

		int Searches = 0, Walking = 0, Dropping = 0;

		for (auto& [Controller, Index] : State.Bots)
		{
			if (!FishBots::IsLive(Controller, Index) || Controller->IsActorBeingDestroyed() || Tick.IsOnBus(Controller))
				continue;

			// The two bots of nav11.h's test are left alone while it runs.
			if (std::any_of(Nav11::State.Pushed.begin(), Nav11::State.Pushed.end(), [&, Bot = Controller](const Nav11::FPushed& One) { return One.Controller == Bot; }))
				continue;

			auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());

			if (!Pawn || Pawn->IsActorBeingDestroyed() || Pawn->GetHealth() <= 0.f)
				continue;

			auto& Walker = GetWalker(Controller);
			bool bOnGround = FishBots::Native::GetMovementMode(Pawn) == 1;

			// Many bots landed in lakes and rivers and never moved again, because they swam instead of standing (11.50, 30 December).
			if (double Height = Pawn->GetActorLocation().Z; std::abs(Height - Walker.Height) > 100 || Time < Walker.HeightSince)
			{
				Walker.Height = Height;
				Walker.HeightSince = Time;
			}

			bool bSwims = !bOnGround && Time - Walker.HeightSince > 3.f;
			bool bGuard = Nav11::IsGuard(Controller);
			Walker.bInMatch = Tick.bInMatch && !bGuard;

			if (FishBots::Dist3D(Pawn->GetActorLocation(), Walker.Origin) >= 1000)
			{
				Walker.Origin = Pawn->GetActorLocation();
				Walker.OriginSince = Time;
				Walker.OutAngle = -1.f;
				Walker.bBreaks = false;
			}

			if (Walker.bDrops)
			{
				if (!bOnGround && !bSwims)
				{
					++Dropping;
					Fly(Controller, Pawn, Walker);
					continue;
				}

				Walker.bDrops = false;
				Walker.RestUntil = Time + 1.f;
			}

			if (Walker.bAway && !bSwims)
			{
				Walker.Doing = "in a fight";
				continue;
			}

			if (Walker.Next < Walker.Points.size())
			{
				++Walking;
				Walker.Doing = Walker.bOurs ? "on the way to loot" : "on a path";
				Step(Controller, Pawn, Walker, Time);
				continue;
			}

			if (bGuard) // It has its post, and only goes where the game sends it.
			{
				Walker.Doing = "on guard";
				continue;
			}

			if (Walker.bOurs && !bSwims || !bOnGround && !bSwims || Time < Walker.RestUntil || Searches >= 4)
			{
				Walker.Doing = Walker.bOurs ? "waiting for loot" : !bOnGround ? "in the air" : "resting";
				continue;
			}

			++Searches;
			FVector Goal;
			std::vector<FVector> Points;

			bool bEscapes = Tick.bInMatch && (bSwims || Walker.Fails >= 2 && (Walker.Fails % 2 == 0 || Walker.bBreaks)) && FindGroundNear(Controller, Walker, Points);
			State.Escapes += bEscapes;
			bool bFound = bEscapes || PickGoal(Controller, Tick.bInMatch, Walker.Fails, Goal) && FindPath(Controller, Goal, Points);
			Walker.Doing = bEscapes ? "going straight" : "on a path";

			// After a few tries any way will do, or a bot could stay behind in the storm.
			if (bFound && !bEscapes && Walker.Fails < 5 && BadSpots::Crosses(Points))
			{
				++State.Avoided;
				++Walker.Fails;
				Walker.RestUntil = Time + 0.3f;
			}
			else if (bFound)
			{
				++State.FromUs;
				Take(Controller, Walker, std::move(Points), false, Time);
			}
			else
			{
				++State.NoPath;
				++Walker.Fails;
				++Walker.NoWays;
				Walker.Doing = "without a path";
				Walker.RestUntil = Time + 1.f;
			}
		}

		if (Time >= State.NextLog && !State.Bots.empty())
		{
			State.NextLog = Time + 10.f;
			TestMode::DescribeBot = Describe;
			BadSpots::Save();
			LOG_INFO(LogAI, "Walk11: {} bots, {} walking, {} dropping; orders from the game {} ({} not readable, {} used), from us {} ({} times no path); {} arrived, {} got stuck, {} swings at things in the way, {} broken, {} ways past known bad places dropped, {} went straight to better ground.", State.Bots.size(), Walking, Dropping,
				State.Requests, State.Unread, State.FromGame, State.FromUs, State.NoPath, State.Finished, State.GaveUp, State.Swings, State.Broken, State.Avoided, State.Escapes);
		}
	}

	inline void Tick(float Time, bool bInMatch, bool (*IsOnBus)(AActor*))
	{
		static int Failed = 0;

		if (Failed >= 3 || AI26::HasFlag("-nobotwalk"))
			return;

		FTick Tick{ Time, bInMatch, IsOnBus };
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void* Context) { TickUnguarded(*(FTick*)Context); }, &Tick, &Address))
		{
			++Failed;
			LOG_ERROR(LogAI, "Walk11: caught a crash at exe+0x{:x}{}.", __int64(Address) - __int64(GetModuleHandleW(0)), Failed >= 3 ? "; bots don't walk until the server restarts" : "");
		}
	}
}
