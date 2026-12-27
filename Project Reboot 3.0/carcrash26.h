#pragma once

// 26.30: damage to a car that crashes, and to animals, guards and bots it runs into. The game only works both out on a real server,
// which this exe can't be. So look at where the cars that players drive are: one that loses a lot of its speed at once and stays
// slow has crashed. (-nocrashdamage turns it off.)

#include "reboot.h"
#include "fishbots.h"
#include "vehicles.h"
#include "FortDagwoodVehicle.h"
#include "carbody26.h"
#include "npcloot26.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace CarCrash26
{
	// Our own numbers, the game's aren't known. The speeds are from 200 ms each; hard braking stays below LeastKmH between them.
	// Crashes at town speeds (50 to 70 km/h) have to count: with 400 ms in between and 40 km/h, a whole match had none.
	constexpr ULONGLONG Span = 200, Gap = 200, Keep = 900, Pause = 1000; // ms
	constexpr double LeastKmH = 25.0, DamagePerKmH = 2.0, MostDamage = 200.0, OtherCarReach = 550.0;
	constexpr double LeastHitKmH = 20.0, HitDamagePerKmH = 0.6, MostHitDamage = 80.0;

	struct FCar
	{
		int Index = -1;
		std::deque<std::pair<ULONGLONG, FVector>> Places;
		ULONGLONG LastCrash = 0;
		ULONGLONG SlowSince = 0; // may have crashed
		double FastKmH = 0;      // before that
		FVector SlowAt{};
		ULONGLONG LastSeen = 0;
	};

	inline int Moves = 0; // places sent by the drivers' games

	inline std::map<AActor*, FCar> Cars;

	inline float GetHealth(AActor* Car)
	{
		static FishBots::FnCall Call("/Script/FortniteGame.FortAthenaVehicle.GetHealth");
		return Call.IsValid() && Call.Reset().Call(Car) ? Call.Get<float>("ReturnValue", -1.f) : -1.f;
	}

	inline float GetMaxHealth(AActor* Car)
	{
		static FishBots::FnCall Call("/Script/FortniteGame.FortAthenaVehicle.GetMaxHealth");
		return Call.IsValid() && Call.Reset().Call(Car) ? Call.Get<float>("ReturnValue", -1.f) : -1.f;
	}

	// At 0 the game itself sets the car on fire and blows it up a little later.
	inline void SetHealth(AActor* Car, float Health, float Max)
	{
		static FishBots::FnCall Call("/Script/FortniteGame.FortAthenaVehicle.SetHealthPercent");

		if (!Call.IsValid() || Max <= 0.f)
			return;

		Call.Reset();
		*(float*)Call.Params.data() = std::clamp(Health / Max, 0.f, 1.f); // its only parameter
		Call.Call(Car);
	}

	inline void Damage(AActor* Car, float Amount, double KmH, bool bHitByOther = false)
	{
		static FLogBudget Budget{ 60 };
		float Before = GetHealth(Car), Max = GetMaxHealth(Car);

		if (Before > 0.f)
			SetHealth(Car, Before - Amount, Max);

		if (Budget.Take())
			LOG_INFO(LogDev, "Car crash: {} {} {:.0f} km/h at once, damage {:.0f}, health {:.0f} > {:.0f} of {:.0f}.", Car->GetName(), bHitByOther ? "was hit by a car that lost" : "lost", KmH, Amount, Before, GetHealth(Car), Max);
	}

	// Damage to every car, also from shots: write down what becomes of it, and help when the game doesn't finish a wreck.
	struct FWatched
	{
		int Index = -1;
		float Health = -1.f;
		bool bFire = false, bExploded = false;
		ULONGLONG ZeroAt = 0, ExplodedAt = 0;
	};

	inline bool ReadFlag(AActor* Car, const char* Name)
	{
		int Offset = Car->GetOffset(Name, false);
		return Offset != -1 && Car->ReadBitfieldValue(Offset, GetFieldMask(Car->GetProperty(Name, false)));
	}

	inline void WatchCars(ULONGLONG Time)
	{
		constexpr ULONGLONG BurnTime = 12000, WreckTime = 4000; // ms, longer than the game needs
		static std::map<AActor*, FWatched> Watched;
		static ULONGLONG Next = 0;
		static FLogBudget Budget{ 150 };
		static FishBots::FnCall Eject("/Script/FortniteGame.FortAthenaVehicle.EjectAllPlayers");

		if (Time < Next)
			return;

		Next = Time + 500;
		auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaVehicle::StaticClass());

		for (int i = 0; i < All.Num(); ++i)
		{
			auto Car = All.at(i);

			if (!Car || Car->IsActorBeingDestroyed())
				continue;

			auto& State = Watched[Car];
			float Health = GetHealth(Car);

			if (State.Index != Car->InternalIndex)
			{
				State = {};
				State.Index = Car->InternalIndex;
				State.Health = Health;
				static FLogBudget Starts{ 5 };

				if (Starts.Take())
					LOG_INFO(LogDev, "Car health: {} has {:.0f} of {:.0f}.", Car->GetName(), Health, GetMaxHealth(Car));
			}

			bool bChanged = std::abs(Health - State.Health) > 0.5f;

			if (!bChanged && Health > 0.f)
				continue;

			bool bFire = ReadFlag(Car, "bOnFire"), bExploded = ReadFlag(Car, "bExploded");

			if ((bChanged || bFire != State.bFire || bExploded != State.bExploded) && Budget.Take())
				LOG_INFO(LogDev, "Car health: {} went from {:.0f} to {:.0f}, on fire {}, exploded {}.", Car->GetName(), State.Health, Health, bFire, bExploded);

			State.Health = Health;
			State.bFire = bFire;
			State.bExploded = bExploded;

			if (Health > 0.f || GetMaxHealth(Car) <= 0.f)
			{
				State.ZeroAt = 0;
				continue;
			}

			if (!State.ZeroAt)
				State.ZeroAt = Time;

			if (bExploded && !State.ExplodedAt)
				State.ExplodedAt = Time;

			if (State.ExplodedAt ? Time - State.ExplodedAt < WreckTime : Time - State.ZeroAt < BurnTime)
				continue;

			// carbody26.h keeps cars from going away by themselves, so a wreck has to be taken away here.
			LOG_INFO(LogDev, "Car health: {} is still there {} ms after it reached 0 (exploded {}), removing it.", Car->GetName(), Time - State.ZeroAt, bExploded);
			Eject.Reset().Call(Car);
			Car->K2_DestroyActor();
			State = {};
		}

		All.Free();
	}

	inline void OnDriven(AActor* Car, const FVector& Velocity)
	{
		++Moves;
	}

	// Shots at tires. The game only pops them from its blueprints, which don't get to it here, so work out from the place of the hit
	// which wheel it was. The measures are for the usual cars, and the damage a tire takes is our own number.
	constexpr float TireHealth = 50.f;

	struct FShot
	{
		AActor* Car;
		int Index;
		FVector At;
		float Damage;
	};

	inline std::vector<FShot> Shots;

	inline void OnShot(UObject* HitActor, const FVector& At, float Damage)
	{
		static auto CarClass = std::abs(Fortnite_Version - 26.30) < 0.001 ? AFortDagwoodVehicle::StaticClass() : nullptr;

		if (HitActor && CarClass && Damage > 0.f && HitActor->IsA(CarClass) && Shots.size() < 100)
			Shots.push_back({ (AActor*)HitActor, HitActor->InternalIndex, At, Damage });
	}

	inline void TickShots()
	{
		static FishBots::FnCall Bounds("/Script/Engine.Actor.GetActorBounds"), Pop("/Script/FortniteGame.FortAthenaVehicle.OnPoppedTire");
		static const char* Names[] = { "front right", "front left", "back right", "back left" }; // ETireLocations
		static std::map<std::pair<int, int>, float> Taken; // car and wheel -> damage so far
		static FLogBudget Budget{ 60 };
		auto Now = std::move(Shots);
		Shots.clear();

		for (auto& Shot : Now)
		{
			if (GetObjectByIndex(Shot.Index) != Shot.Car || Shot.Car->IsActorBeingDestroyed())
				continue;

			Bounds.Reset().Set<bool>("bOnlyCollidingComponents", true).Call(Shot.Car);
			auto Middle = Bounds.Get<FVector>("Origin", Shot.Car->GetActorLocation()), Half = Bounds.Get<FVector>("BoxExtent", FVector{});
			auto Car = Shot.Car->GetActorLocation();
			double Yaw = Shot.Car->GetActorRotation().Yaw * 3.14159265358979 / 180.0, X = Shot.At.X - Car.X, Y = Shot.At.Y - Car.Y;
			double Forward = X * std::cos(Yaw) + Y * std::sin(Yaw), Side = Y * std::cos(Yaw) - X * std::sin(Yaw), Up = Shot.At.Z - (Middle.Z - Half.Z);
			bool bWheel = std::abs(Forward) > 85 && std::abs(Forward) < 200 && std::abs(Side) > 55 && Up < 80;
			int Wheel = (Forward > 0 ? 0 : 2) + (Side > 0 ? 0 : 1);
			static int TiresOffset = Shot.Car->GetOffset("TireStates", false);
			auto Tires = TiresOffset != -1 ? Shot.Car->GetPtr<TArray<uint8>>(TiresOffset) : nullptr;
			bool bPop = false;

			if (bWheel && Tires && Tires->Num() == 4 && Tires->at(Wheel) == 0)
			{
				auto& Damage = Taken[{ Shot.Index, Wheel }];
				Damage += Shot.Damage;
				bPop = Damage >= TireHealth;

				if (bPop)
				{
					Damage = 0.f;
					Pop.Reset();

					if (Pop.IsValid())
						*(int*)Pop.Params.data() = Wheel;

					if (Pop.Params.size() >= 8)
						Pop.Params[4] = 1;

					Pop.Call(Shot.Car);
				}
			}

			if (Budget.Take())
				LOG_INFO(LogDev, "Car shot: {} for {:.0f}, {:.0f} forward, {:.0f} right, {:.0f} up{}.", Shot.Car->GetName(), Shot.Damage, Forward, Side, Up,
					!bWheel ? "" : std::format(", the {} wheel of {}{}", Names[Wheel], Tires ? Tires->Num() : -1, bPop ? std::format(", popped (state {})", (int)Tires->at(Wheel)) : ""));
		}
	}

	// km/h along the ground from one time to another, or -1 when that isn't known.
	inline double GetSpeed(const FCar& State, ULONGLONG From, ULONGLONG To)
	{
		const std::pair<ULONGLONG, FVector>*First = nullptr, *Last = nullptr;

		for (auto& Place : State.Places)
		{
			if (Place.first <= From)
				First = &Place;

			if (Place.first <= To)
				Last = &Place;
		}

		if (!First || !Last || Last->first <= First->first)
			return -1;

		return std::hypot((double)(Last->second.X - First->second.X), (double)(Last->second.Y - First->second.Y)) / (double)(Last->first - First->first) * 1000.0 * 0.036;
	}

	inline void WatchSpeed(AActor* Car, FCar& State, double Speed, ULONGLONG Time)
	{
		if (State.SlowSince)
		{
			// When only the driver's connection stalled, the car has jumped ahead by now.
			if (Time - State.SlowSince < 300)
				return;

			auto At = Car->GetActorLocation();
			double Since = std::hypot((double)(At.X - State.SlowAt.X), (double)(At.Y - State.SlowAt.Y)) / (double)(Time - State.SlowSince) * 1000.0 * 0.036;
			double Lost = State.FastKmH - Since;
			State.SlowSince = 0;

			if (Lost < LeastKmH)
				return;

			State.LastCrash = Time;
			float Amount = (float)(std::min)((Lost - LeastKmH) * DamagePerKmH + 15.0, MostDamage);
			Damage(Car, Amount, Lost);

			// The car it ran into, if it was one.
			auto Others = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaVehicle::StaticClass());

			for (int i = 0; i < Others.Num(); ++i)
			{
				auto Other = Others.at(i);

				if (Other && Other != Car && !Other->IsActorBeingDestroyed() && Vehicles26::Distance(Other->GetActorLocation(), At) < OtherCarReach)
					Damage(Other, Amount, Lost, true);
			}

			Others.Free();
			return;
		}

		double Before = GetSpeed(State, Time - Gap - Span, Time - Gap);

		if (Before < 0 || Before > 400 || Before - Speed < LeastKmH || Time - State.LastCrash < Pause)
			return;

		State.SlowSince = Time;
		State.FastKmH = Before;
		State.SlowAt = Car->GetActorLocation();
	}

	// Somebody a car threw. The game's own launch is stopped by the car itself, which is already on top of an animal by then (it went
	// 0 to 46 cm at 19:41 on 26 December, and stayed inside the car). So animals fly on a path of our own, that ignores that car.
	struct FThrown
	{
		AFortPawn* Pawn;
		int Index, Serial;
		AActor* Car;
		int CarIndex;
		FVector From, At, Velocity;
		ULONGLONG Since, Last;
		bool bOurs = false;
		double Height = 90; // of its middle above the ground
	};

	inline std::vector<FThrown> Thrown;

	inline void TickThrown(ULONGLONG Time)
	{
		static FishBots::FnCall Move("/Script/Engine.Actor.K2_SetActorLocation"), SetMode("/Script/Engine.CharacterMovementComponent.SetMovementMode");
		static FLogBudget Budget{ 30 };
		constexpr double Reach = 70; // half its length

		for (size_t i = Thrown.size(); i-- > 0;)
		{
			auto& Throw = Thrown[i];

			if (!NpcLoot26::Same(Throw.Pawn, Throw.Index, Throw.Serial) || Throw.Pawn->IsActorBeingDestroyed() || NpcLoot26::IsDead(Throw.Pawn))
			{
				Thrown.erase(Thrown.begin() + i);
				continue;
			}

			double Step = (std::min)((double)(Time - Throw.Last) / 1000.0, 0.1);

			if (!Throw.bOurs)
			{
				if (Time - Throw.Since < 120)
					continue;

				Throw.At = Throw.Pawn->GetActorLocation();
				Throw.Last = Time;
				double Gone = Vehicles26::Distance(Throw.At, Throw.From);
				Throw.bOurs = Gone < 60;

				if (Budget.Take())
					LOG_INFO(LogDev, "Car crash: {} was thrown {:.0f} cm by the game{}.", Throw.Pawn->GetName(), Gone, Throw.bOurs ? ", so we throw it" : "");

				if (!Throw.bOurs)
					Thrown.erase(Thrown.begin() + i);

				continue;
			}

			if (Step <= 0)
				continue;

			Throw.Last = Time;
			auto Car = GetObjectByIndex(Throw.CarIndex) == Throw.Car && !Throw.Car->IsActorBeingDestroyed() ? Throw.Car : nullptr;
			FVector Point{}, Normal{};
			double Along = std::hypot((double)Throw.Velocity.X, (double)Throw.Velocity.Y);
			bool bLanded = false;

			// Something in the way: a wall or a tree. It drops down in front of it.
			if (Along > 1)
			{
				double X = Throw.Velocity.X / Along, Y = Throw.Velocity.Y / Along, Far = Along * Step + Reach;
				FVector Ahead = Throw.At;
				Ahead.X += X * Far;
				Ahead.Y += Y * Far;
				Ahead.Z += (std::max)((double)Throw.Velocity.Z * Step, 0.0);

				if (CarBody26::Trace(Throw.Pawn, Car, Throw.At, Ahead, Point, Normal) && Normal.Z < 0.7)
					Throw.Velocity.X = Throw.Velocity.Y = 0;
			}

			auto To = Throw.At;
			To.X += Throw.Velocity.X * Step;
			To.Y += Throw.Velocity.Y * Step;
			To.Z += Throw.Velocity.Z * Step;
			Throw.Velocity.Z -= 980 * Step;

			// The ground below: from its middle, so that a slope it flies into counts too.
			if (Throw.Velocity.Z < 300)
			{
				auto Above = To, Below = To;
				Above.Z = (std::max)((double)Throw.At.Z, (double)To.Z) + 100;
				Below.Z -= Throw.Height;

				if (CarBody26::Trace(Throw.Pawn, Car, Above, Below, Point, Normal))
				{
					To.Z = Point.Z + Throw.Height + 2;
					bLanded = Throw.Velocity.Z < 0;
				}
			}

			bool bOver = bLanded || Time - Throw.Since > 3000;
			Throw.At = To;
			Move.Reset().Set<FVector>("NewLocation", To).Set<bool>("bSweep", false).Set<bool>("bTeleport", false).Call(Throw.Pawn);

			// Falling with this speed, which players' games use to fill in the time between two places. Afterwards it lands by itself.
			int Offset = Throw.Pawn->GetOffset("CharacterMovement", false);

			if (auto Movement = Offset != -1 ? Throw.Pawn->Get<UObject*>(Offset) : nullptr)
			{
				static int VelocityOffset = Movement->GetOffset("Velocity", false);
				SetMode.Reset().Set("NewMovementMode", (uint8)3).Call(Movement);

				if (VelocityOffset != -1)
					Movement->Get<FVector>(VelocityOffset) = bOver ? FVector{} : Throw.Velocity;
			}

			Throw.Pawn->ForceNetUpdate();

			if (bOver)
			{
				if (Budget.Take())
					LOG_INFO(LogDev, "Car crash: {} flew {:.0f} cm in {} ms and {}.", Throw.Pawn->GetName(), Vehicles26::Distance(To, Throw.From), Time - Throw.Since, bLanded ? "landed" : "never landed");

				Thrown.erase(Thrown.begin() + i);
			}
		}
	}

	inline void RunOver(AActor* Car, AFortPlayerControllerAthena* Driver, APawn* DriverPawn, AFortPawn* Victim, bool bBot, double KmH, ULONGLONG Time)
	{
		static std::map<AActor*, ULONGLONG> LastHit;
		static FLogBudget Budget{ 30 };
		static FishBots::FnCall Launch("/Script/Engine.Character.LaunchCharacter");
		static auto ForceKillFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.ForceKill");
		constexpr double HalfLength = 280, HalfWidth = 150, HalfHeight = 220;

		if (!Victim || Victim == DriverPawn || Victim->IsActorBeingDestroyed())
			return;

		auto At = Car->GetActorLocation(), To = Victim->GetActorLocation();
		double X = To.X - At.X, Y = To.Y - At.Y;

		if (std::abs(X) > 700 || std::abs(Y) > 700 || std::abs(To.Z - At.Z) > HalfHeight)
			return;

		double Yaw = Car->GetActorRotation().Yaw * 3.14159265358979 / 180.0, Forward = X * std::cos(Yaw) + Y * std::sin(Yaw), Side = Y * std::cos(Yaw) - X * std::sin(Yaw);

		// The driver's own game shows the car further on than we know it, and hears of the hit later still. So a hit counts a little early.
		double Early = (std::min)(KmH / 0.036 * 0.15, 350.0);

		if (Forward > HalfLength + Early || Forward < -HalfLength || std::abs(Side) > HalfWidth || NpcLoot26::IsDead(Victim) || CarBody26::GetCar(Victim))
			return;

		auto& Last = LastHit[Victim];

		if (Time - Last < 1000)
			return;

		Last = Time;
		float Amount = (float)(std::min)(KmH * HitDamagePerKmH, MostHitDamage), Health = Victim->GetHealth(), Shield = Victim->GetShield();
		float FromShield = (std::min)(Shield, Amount), Left = Health - (Amount - FromShield);

		if (bBot)
			FishBots::OnPawnHit((AFortPawn*)DriverPawn, Victim, Amount); // for the kill's credit
		else
			NpcKill26::OnHit((AFortPawn*)DriverPawn, Victim);

		if (FromShield > 0.f)
			Victim->SetShield(Shield - FromShield);

		if (Left > 0.f)
		{
			// Thrown the way the car goes, and out of its way.
			auto& Places = Cars[Car].Places;
			auto Push = Places.back().second - Places.front().second;
			double Length = (std::max)(std::hypot((double)Push.X, (double)Push.Y), 1.0), Speed = KmH / 0.036;
			FVector Velocity{};
			Velocity.X = Push.X / Length * Speed * 1.2;
			Velocity.Y = Push.Y / Length * Speed * 1.2;
			Velocity.Z = 450;
			Victim->SetHealth(Left);

			if (Victim->IsA(AFortPlayerPawn::StaticClass()))
				Launch.Reset().Set<FVector>("LaunchVelocity", Velocity).Set<bool>("bXYOverride", true).Set<bool>("bZOverride", true).Call(Victim);

			if (!bBot)
			{
				static FishBots::FnCall Stop("/Script/Engine.Controller.StopMovement");

				if (auto Controller = ((APawn*)Victim)->GetController())
					Stop.Reset().Call(Controller); // its walk

				Animals26::Rest(Victim, 1500);
				std::erase_if(Thrown, [&](const FThrown& Throw) { return Throw.Pawn == Victim; });
				FThrown Throw{ Victim, Victim->InternalIndex, Vehicles26::GetSerial(Victim), Car, Car->InternalIndex, To, To, Velocity, Time, Time };
				Throw.bOurs = !Victim->IsA(AFortPlayerPawn::StaticClass()); // the game's launch does work for people
				FVector Point{}, Normal{};

				if (CarBody26::Trace(Victim, Car, To, FVector{ To.X, To.Y, To.Z - 250 }, Point, Normal))
					Throw.Height = std::clamp((double)(To.Z - Point.Z), 20.0, 150.0);

				// From the front of the car, not from inside it.
				if (Throw.bOurs && Forward < HalfLength)
				{
					auto Front = To;
					Front.X += std::cos(Yaw) * (HalfLength - Forward);
					Front.Y += std::sin(Yaw) * (HalfLength - Forward);

					if (!CarBody26::Trace(Victim, Car, To, Front, Point, Normal))
						Throw.At = Front;
				}

				Thrown.push_back(Throw);
			}
		}
		else if (ForceKillFn)
		{
			struct { FGameplayTag DeathReason; AController* KillerController; AActor* KillerActor; } Params{ {}, (AController*)Driver, DriverPawn };
			Victim->ProcessEvent(ForceKillFn, &Params);
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "Car crash: {} ran over {} at {:.0f} km/h, damage {:.0f}, health {:.0f} > {:.0f}.", Car->GetName(), Victim->GetName(), KmH, Amount, Health, (std::max)(Left, 0.f));
	}

	template <typename T>
	inline void TickUnguarded(T* Driver)
	{
		static ULONGLONG NextLog = 0;
		static double Fastest = 0;
		auto Time = GetTickCount64();
		TickThrown(Time);
		WatchCars(Time);
		TickShots();
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? Cast<AFortPlayerControllerAthena>(Connections.at(i)->GetPlayerController()) : nullptr;
			auto Pawn = Controller ? Controller->GetPawn() : nullptr;
			auto Car = Pawn ? CarBody26::GetCar(Pawn) : nullptr;

			if (!Car)
				continue;

			auto& State = Cars[Car];

			if (State.LastSeen == Time) // the passengers come along
				continue;

			if (State.Index != Car->InternalIndex || Time - State.LastSeen > 1000)
			{
				auto LastCrash = State.Index == Car->InternalIndex ? State.LastCrash : 0;
				State = {};
				State.Index = Car->InternalIndex;
				State.LastCrash = LastCrash;
			}

			State.LastSeen = Time;
			State.Places.push_back({ Time, Car->GetActorLocation() });

			while (Time - State.Places.front().first > Keep)
				State.Places.pop_front();

			double Speed = GetSpeed(State, Time - Span, Time);

			if (Speed < 0)
				continue;

			Fastest = (std::max)(Fastest, Speed);
			WatchSpeed(Car, State, Speed, Time);

			if (Speed < LeastHitKmH || Speed > 400)
				continue;

			for (auto& Npc : NpcLoot26::Npcs)
			{
				if (!Npc.DiedAt && NpcLoot26::Same(Npc.Pawn, Npc.Index, Npc.Serial))
					RunOver(Car, Controller, Pawn, Npc.Pawn, false, Speed, Time);
			}

			for (auto Bot : FishBots::AllBots)
			{
				if (Bot->Pawn && FishBots::IsLive(Bot->Pawn, Bot->PawnIndex))
					RunOver(Car, Controller, Pawn, Bot->Pawn, true, Speed, Time);
			}
		}

		if (Fastest > 0 && Time > NextLog)
		{
			NextLog = Time + 20000;
			LOG_INFO(LogDev, "Car crash: driving, {:.0f} km/h at most, {} places sent by drivers.", Fastest, Moves);
			Fastest = 0;
			Moves = 0;
		}
	}

	// The game's own code takes a player out of a car, from 21 places. At 19:47 on 26 December it did so at 50 km/h without anybody
	// asking and without a trace, so write down where it came from.
	inline void(__fastcall* ExitOriginal)(AActor* Pawn, uint8 Behavior, uint8 Second) = nullptr;

	inline void __fastcall ExitHook(AActor* Pawn, uint8 Behavior, uint8 Second)
	{
		static FLogBudget Budget{ 100 };
		constexpr __int64 Request = 0x87F7BB4; // the request of a player's game, and our own calls
		auto Car = CarBody26::GetCar(Pawn);

		if (Car && Budget.Take())
		{
			void* Frames[14] = {};
			int Count = CaptureStackBackTrace(1, 14, Frames, nullptr);
			std::string Trace;
			bool bAsked = false;

			for (int i = 0; i < Count; ++i)
			{
				auto Rva = __int64(Frames[i]) - __int64(GetModuleHandleW(0));
				bAsked = bAsked || Rva > Request && Rva < Request + 0x140;
				Trace += std::format(" {:x}", Rva);
			}

			auto Known = Cars.find(Car);
			auto At = Car->GetActorLocation();
			auto Rotation = Car->GetActorRotation();
			LOG_INFO(LogDev, "Car exit: {} leaves {} ({}), {} / {}, {:.0f} km/h, at {:.0f} {:.0f} {:.0f}, pitch {:.0f}, roll {:.0f}, health {:.0f}, from{}.", Pawn->GetName(), Car->GetName(),
				bAsked ? "asked for" : "nobody asked", (int)Behavior, (int)Second, Known != Cars.end() ? GetSpeed(Known->second, GetTickCount64() - Span, GetTickCount64()) : -1.0,
				(double)At.X, (double)At.Y, (double)At.Z, (double)Rotation.Pitch, (double)Rotation.Roll, GetHealth(Car), Trace);
		}

		ExitOriginal(Pawn, Behavior, Second);
	}

	template <typename T>
	inline void Tick(T* Driver)
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-nocrashdamage") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		OnVehicleDriven = OnDriven;

		if (static bool bHooked = false; !bHooked)
		{
			bHooked = true;

			if (auto Exit = RvaOnBuild(26.30, 0x87E3BF0))
				Hooking::MinHook::Hook((PVOID)Exit, (PVOID)ExitHook, (PVOID*)&ExitOriginal, "ExitCar");
		}

		if (!FishBots::RunGuarded([](void* Context) { TickUnguarded((T*)Context); }, Driver, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Car crash: caught a crash at exe+0x{:x}, so cars take no crash damage any more this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
