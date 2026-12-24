#pragma once

// 26.x: cars. The map's vehicle spawners stream in around the players, long after the one time we used to spawn from them
// (before the server listens). So look for spawners near a player all the time, and give each its car. A car that nobody
// touched goes away again when all players are far off, because the ground under it is unloaded then; it comes back later.

#include "reboot.h"
#include "FortGameStateAthena.h"
#include "FortPlayerControllerAthena.h"
#include "GameplayStatics.h"
#include "vehicles.h"
#include "livingworld26.h"
#include "displaycase26.h"
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace Vehicles26
{
	constexpr double SpawnDistance = 25000.0, RemoveDistance = 45000.0; // cm
	constexpr double TouchedDistance = 500.0;

	struct FCar
	{
		AActor* Actor = nullptr;
		int Index = -1, Serial = -1;
		FVector At{};
		bool bDone = false; // somebody took it, or it can't be spawned
		int Failures = 0;
	};

	inline double Distance(const FVector& A, const FVector& B)
	{
		return std::sqrt(std::pow(A.X - B.X, 2) + std::pow(A.Y - B.Y, 2) + std::pow(A.Z - B.Z, 2));
	}

	inline int GetSerial(AActor* Actor)
	{
		auto Item = GetItemByIndex(Actor->InternalIndex);
		return Item ? Item->SerialNumber : 0;
	}

	inline bool IsAlive(const FCar& Car)
	{
		auto Item = Car.Actor ? GetItemByIndex(Car.Index) : nullptr;
		return Item && Item->Object == Car.Actor && Item->SerialNumber == Car.Serial && !Car.Actor->IsActorBeingDestroyed();
	}

	// Where the players are, or whoever they are watching.
	inline std::vector<FVector> GetPlayerLocations()
	{
		std::vector<FVector> Locations;
		static auto GetViewTargetFn = FindObject<UFunction>(L"/Script/Engine.Controller.GetViewTarget");
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AFortPlayerControllerAthena*)Controllers.at(i);

			if (!Controller)
				continue;

			AActor* Target = Controller->GetPawn();

			if (!Target && GetViewTargetFn)
				Controller->ProcessEvent(GetViewTargetFn, &Target);

			if (Target)
				Locations.push_back(Target->GetActorLocation());
		}

		Controllers.Free();
		return Locations;
	}

	inline void Tick()
	{
		static ULONGLONG NextCheck = 0, NextLog = 0;
		static std::map<std::tuple<int, int, int>, FCar> Cars; // by the spawner's place, since a spawner is a new object each time it streams in
		static int Spawned = 0, Removed = 0;
		auto Time = GetTickCount64();

		if (Fortnite_Version < 26 || Time < NextCheck)
			return;

		NextCheck = Time + 500;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState)
			return;

		// Before anybody joins and the map loads around them: whatever wants to spawn something reports to it only once.
		LivingWorld26::Start(GameState);

		if (GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		auto Players = GetPlayerLocations();

		if (Players.empty())
			return;

		LivingWorld26::LogState(GameState);
		DisplayCase26::Tick(Players);
		LivingWorld26::LogResult(GameState);

		auto Nearest = [&](const FVector& At) {
			double Best = 1e12;

			for (auto& Player : Players)
				Best = (std::min)(Best, Distance(At, Player));

			return Best;
		};

		for (auto& [Key, Car] : Cars)
		{
			if (!Car.Actor || Car.bDone)
				continue;

			if (!IsAlive(Car) || Distance(Car.Actor->GetActorLocation(), Car.At) > TouchedDistance)
			{
				Car.bDone = true; // blown up or driven away
				Car.Actor = nullptr;
			}
			else if (Nearest(Car.At) > RemoveDistance)
			{
				Car.Actor->K2_DestroyActor();
				Car.Actor = nullptr;
				++Removed;
			}
		}

		static auto SpawnerClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicleSpawner");

		if (!SpawnerClass)
			return;

		auto Spawners = UGameplayStatics::GetAllActorsOfClass(GetWorld(), SpawnerClass);
		int Count = Spawners.Num(), ThisTime = 0;

		for (int i = 0; i < Spawners.Num() && ThisTime < 2; ++i) // a new kind of car has to be loaded first, so a few at a time
		{
			auto Spawner = Spawners.at(i);

			if (!Spawner || Spawner->IsActorBeingDestroyed())
				continue;

			auto At = Spawner->GetActorLocation();

			if (Nearest(At) > SpawnDistance)
				continue;

			auto& Car = Cars[{ (int)At.X, (int)At.Y, (int)At.Z }];

			if (Car.Actor || Car.bDone)
				continue;

			++ThisTime;
			auto Actor = SpawnVehicleFromSpawner(Spawner);

			if (!Actor)
			{
				Car.bDone = ++Car.Failures >= 3;
				continue;
			}

			Car.Actor = Actor;
			Car.Index = Actor->InternalIndex;
			Car.Serial = GetSerial(Actor);
			Car.At = Actor->GetActorLocation();

			if (++Spawned <= 60)
				LOG_INFO(LogDev, "Vehicles: {} spawned {} at {:.0f} {:.0f} {:.0f}.", ((UObject*)Spawner)->GetName(), Actor->GetName(), (double)At.X, (double)At.Y, (double)At.Z);
		}

		Spawners.Free();

		if (Time >= NextLog)
		{
			NextLog = Time + 60000;

			LOG_INFO(LogDev, "Vehicles: {} spawners in the loaded map, {} spawned so far, {} put away.", Count, Spawned, Removed);
		}
	}
}
