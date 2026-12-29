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
#include "testmode.h"
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace Vehicles26
{
	constexpr double SpawnDistance = 25000.0, RemoveDistance = 45000.0; // cm
	constexpr double TouchedDistance = 500.0;
	constexpr double PlaceDistance = 15000.0; // the ground there has to be loaded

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

	// What should be parked at one of the living world's places for cars, by the name of the place's class
	// (Valet_BasicCar_LWSpawner_C, LW_DirtbikeVehicle_Spawner_C).
	inline UFortVehicleItemDefinition* GetVehicleFor(AActor* Place)
	{
		static std::map<UObject*, UFortVehicleItemDefinition*> Known;
		auto [Found, bNew] = Known.try_emplace((UObject*)Place->ClassPrivate);

		if (!bNew)
			return Found->second;

		static const std::pair<const char*, const char*> Kinds[] = {
			{ "GetAwayCar_Pizza", "VID_Valet_BasicCar_Vehicle_GetAway_Pizza" }, { "GetAwayCar_VIP", "VID_Valet_BasicCar_Vehicle_GetAway_VIP" },
			{ "GetAwayCar", "VID_Valet_BasicCar_Vehicle_GetAway" }, { "BasicCar", "VID_Valet_BasicCar_Vehicle" }, { "BasicTruck", "VID_Valet_BasicTruck_Vehicle" }, { "BigRig", "VID_Valet_BigRig_Vehicle" },
			{ "SportsCar", "VID_Valet_SportsCar_Vehicle" }, { "Taxi", "VID_Valet_TaxiCab_Vehicle" }, { "irt", "VID_Motorcycle_DirtBike_Vehicle" },
			{ "port", "VID_Motorcycle_Sport_Vehicle" }, { "oat", "VID_MeatballVehicle_L" }, { "Meatball", "VID_MeatballVehicle_L" },
		};

		auto Name = ((UObject*)Place->ClassPrivate)->GetName();
		std::string Wanted;

		for (auto& [Part, Vehicle] : Kinds)
		{
			if (Wanted.empty() && Name.find(Part) != std::string::npos)
				Wanted = Vehicle;
		}

		static std::map<std::string, UObject*> Definitions;

		if (Definitions.empty()) // all of them are in memory from the start
		{
			auto DefinitionClass = UFortVehicleItemDefinition::StaticClass();

			for (int i = 0; ChunkedObjects && i < ChunkedObjects->Num(); ++i)
			{
				auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

				if (Object && Object->ClassPrivate == DefinitionClass)
					Definitions.emplace(Object->GetName(), Object);
			}
		}

		if (auto Definition = Definitions.find(Wanted); Definition != Definitions.end())
			Found->second = (UFortVehicleItemDefinition*)Definition->second;
		else if (Wanted.find("GetAway") != std::string::npos)
			Found->second = LoadObject<UFortVehicleItemDefinition>("/GetAwayCar/Vehicle/" + Wanted + "." + Wanted, UFortVehicleItemDefinition::StaticClass());

		LOG_INFO(LogDev, "Vehicles: {} gets {} ({} kinds known).", Name, Found->second ? Wanted : "nothing", Definitions.size());
		return Found->second;
	}

	inline AActor* SpawnVehicleAt(AActor* Place)
	{
		auto Definition = GetVehicleFor(Place);
		auto Class = Definition ? Definition->GetVehicleActorClass() : nullptr;

		static FLogBudget Problems{ 5 };

		if (!Class)
		{
			if (Definition && Problems.Take())
				LOG_WARN(LogDev, "Vehicles: can't load the class of {} ({}).", ((UObject*)Definition)->GetName(), Definition->GetVehicleActorClassSoft()->SoftObjectPtr.ObjectID.GetPathString());

			return nullptr;
		}

		FTransform Transform{};
		Transform.Translation = Place->GetActorLocation() + FVector{ 0, 0, 60 };
		Transform.Rotation = Place->GetActorRotation().Quaternion();
		Transform.Scale3D = { 1, 1, 1 };
		auto Vehicle = GetWorld()->SpawnActor<AActor>(Class, Transform, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn));

		if (!Vehicle && Problems.Take())
			LOG_WARN(LogDev, "Vehicles: the game refused to spawn {}.", ((UObject*)Class)->GetName());

		if (auto WithFuel = Cast<AFortDagwoodVehicle>(Vehicle))
			WithFuel->SetFuel(100);

		return Vehicle;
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
		return Locations.empty() ? TestMode::Places : Locations;
	}

	inline void Tick()
	{
		static ULONGLONG NextCheck = 0, NextLog = 0;
		static std::map<std::tuple<int, int, int>, FCar> Cars; // by the spawner's place, since a spawner is a new object each time it streams in
		static int Spawned = 0, Removed = 0;
		auto Time = GetTickCount64();

		if (!HasServerFixes() || Time < NextCheck)
			return;

		NextCheck = Time + 500;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState)
			return;

		if (Fortnite_Version < 26) // only the holo chests for now
		{
			if (GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
				return;

			auto Players = GetPlayerLocations();

			if (!Players.empty())
				DisplayCase26::Tick(Players);

			return;
		}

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

			// Somebody has driven it (carbody26.h), so it's no longer ours to put away.
			if (IsAlive(Car) && Car.Actor->GetOwner())
			{
				LOG_INFO(LogDev, "Vehicles: {} is somebody's now.", Car.Actor->GetName());
				Car.bDone = true;
				Car.Actor = nullptr;
				continue;
			}

			// Fell through ground that wasn't loaded yet: try again.
			if (IsAlive(Car) && Car.Actor->GetActorLocation().Z < Car.At.Z - 2000 && Nearest(Car.Actor->GetActorLocation()) > 2000)
			{
				Car.Actor->K2_DestroyActor();
				Car.Actor = nullptr;
				Car.bDone = ++Car.Failures >= 3;
				continue;
			}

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

		// 26.30's own cars are parked by the living world, which knows the places but never sets off an event. Do it from here.
		static bool bOwnCars = std::string(GetCommandLineA()).find("-nocars") == std::string::npos;
		static auto PlaceClass = bOwnCars ? FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldVehiclePointProvider") : nullptr;
		auto Places = PlaceClass ? UGameplayStatics::GetAllActorsOfClass(GetWorld(), PlaceClass) : TArray<AActor*>();
		int PlaceCount = Places.Num();

		for (int i = 0; i < Places.Num() && ThisTime < 1; ++i)
		{
			auto Place = Places.at(i);

			if (!Place || Place->IsActorBeingDestroyed())
				continue;

			auto At = Place->GetActorLocation();

			if (Nearest(At) > PlaceDistance)
				continue;

			auto& Car = Cars[{ (int)At.X, (int)At.Y, (int)At.Z }];

			if (Car.Actor || Car.bDone)
				continue;

			// Not every place has a car in every match.
			if (((UObject*)Place)->GetName().find("AlwaysSpawn") == std::string::npos && ((UObject*)Place->ClassPrivate)->GetName().find("AlwaysSpawn") == std::string::npos && rand() % 100 >= 75)
			{
				Car.bDone = true;
				continue;
			}

			static auto VehicleClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");
			auto Others = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VehicleClass);

			for (int j = 0; j < Others.Num(); ++j)
				Car.bDone = Car.bDone || Others.at(j) && Distance(Others.at(j)->GetActorLocation(), At) < 600;

			Others.Free();

			if (Car.bDone)
				continue;

			++ThisTime;
			auto Actor = SpawnVehicleAt(Place);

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
				LOG_INFO(LogDev, "Vehicles: {} got {} at {:.0f} {:.0f} {:.0f}.", ((UObject*)Place)->GetName(), Actor->GetName(), (double)At.X, (double)At.Y, (double)At.Z);
		}

		if (PlaceClass)
			Places.Free();

		if (Time >= NextLog)
		{
			NextLog = Time + 60000;

			LOG_INFO(LogDev, "Vehicles: {} spawners and {} places in the loaded map, {} spawned so far, {} put away.", Count, PlaceCount, Spawned, Removed);
		}
	}
}
