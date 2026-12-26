#pragma once

// 26.30, server: gas pumps. Using one reaches the server, but its blueprint, which should hand out a nozzle, does nothing here
// (15:22 on 26 December). So a pump fills the car next to it, bit by bit, until it's full or drives away.

#include "reboot.h"
#include "bytecodedump26.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include "vehicles26.h"
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace GasPump26
{
	constexpr double Reach = 1200.0;    // cm from the pump to the middle of the car
	constexpr float FuelPerStep = 5.f;  // our own number: an empty tank of 100 takes 5 s
	constexpr ULONGLONG StepTime = 250; // ms

	struct FFilling
	{
		AActor* Car;
		UObject* Tank;
		int CarIndex, CarSerial;
		FVector Pump;
		float Before;
		ULONGLONG Next;
	};

	inline std::vector<FFilling> Filling;

	// The part of a car that holds its fuel, or null.
	inline UObject* GetTank(AActor* Car)
	{
		static auto TankClass = FindObject<UClass>(L"/Script/FortniteGame.FortVehicleFuelComponent");
		static FishBots::FnCall GetComponent("/Script/Engine.Actor.GetComponentByClass");

		if (!TankClass || !GetComponent.IsValid())
			return nullptr;

		GetComponent.Reset().Set<UClass*>("ComponentClass", TankClass).Call(Car);
		return GetComponent.Get<UObject*>("ReturnValue", nullptr);
	}

	inline float GetFuel(UObject* Tank)
	{
		static int Offset = Tank->GetOffset("ServerFuel", false);
		return Offset != -1 ? Tank->Get<float>(Offset) : -1.f;
	}

	inline bool IsPump(AActor* Actor)
	{
		static std::map<UObject*, bool> Classes;
		auto [Found, bNew] = Classes.try_emplace((UObject*)Actor->ClassPrivate);

		if (bNew)
			Found->second = Found->first->GetName().find("GasPump") != std::string::npos;

		return Found->second;
	}

	// A player uses something. True if it was a pump and it fills a car now.
	inline bool Use(AActor* Actor)
	{
		static bool bSupported = std::abs(Fortnite_Version - 26.30) < 0.001;
		static bool bDumped = false;

		if (!bSupported || !Actor || !IsPump(Actor))
			return false;

		if (!bDumped) // its script, to give out the nozzle later
		{
			bDumped = true;
			BytecodeDump26::DumpClass(Actor, true);
			static FishBots::FnCall GetAll("/Script/Engine.Actor.K2_GetComponentsByClass");
			int Offset = GetAll.Offset("ReturnValue");

			if (Offset != -1)
			{
				GetAll.Reset().Set<UClass*>("ComponentClass", FindObject<UClass>(L"/Script/Engine.ActorComponent")).Call(Actor);
				auto& Parts = *(TArray<UObject*>*)(GetAll.Params.data() + Offset);

				for (int i = 0; i < Parts.Num(); ++i)
				{
					if (Parts.at(i) && ((UObject*)Parts.at(i)->ClassPrivate)->GetName().find("GasPump") != std::string::npos)
						BytecodeDump26::DumpClass(Parts.at(i), true);
				}

				Parts.FreeEngine();
			}
		}

		auto At = Actor->GetActorLocation();
		auto Cars = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaVehicle::StaticClass());
		AActor* Best = nullptr;
		UObject* BestTank = nullptr;
		double BestDistance = Reach, Nearest = 1e9;

		for (int i = 0; i < Cars.Num(); ++i)
		{
			auto Car = Cars.at(i);

			if (!Car || Car->IsActorBeingDestroyed())
				continue;

			double Distance = Vehicles26::Distance(At, Car->GetActorLocation());
			Nearest = (std::min)(Nearest, Distance);

			if (Distance >= BestDistance)
				continue;

			if (auto Tank = GetTank(Car))
			{
				Best = Car;
				BestTank = Tank;
				BestDistance = Distance;
			}
		}

		Cars.Free();

		if (!Best)
		{
			LOG_INFO(LogDev, "Gas pump: no car with a tank within {:.0f} m of {}, the nearest car is {:.0f} m away.", Reach / 100, Actor->GetName(), Nearest / 100);
			return false;
		}

		for (auto& Other : Filling)
		{
			if (Other.Car == Best)
				return true;
		}

		Filling.push_back({ Best, BestTank, Best->InternalIndex, Vehicles26::GetSerial(Best), At, GetFuel(BestTank), 0 });
		LOG_INFO(LogDev, "Gas pump: {} fills {}, {:.1f} m away, which has {:.1f}.", Actor->GetName(), Best->GetName(), BestDistance / 100, GetFuel(BestTank));
		return true;
	}

	inline bool IsDone(FFilling& Fill)
	{
		static FishBots::FnCall SetFuel("/Script/FortniteGame.FortVehicleFuelComponent.SetFuel");
		auto Item = GetItemByIndex(Fill.CarIndex);

		if (GetTickCount64() < Fill.Next)
			return false;

		if (!Item || Item->Object != Fill.Car || Item->SerialNumber != Fill.CarSerial || Fill.Car->IsActorBeingDestroyed())
			return true;

		Fill.Next = GetTickCount64() + StepTime;
		float Fuel = GetFuel(Fill.Tank);
		bool bLeft = Vehicles26::Distance(Fill.Pump, Fill.Car->GetActorLocation()) > Reach + 300;

		if (!bLeft && Fuel >= 0.f)
			SetFuel.Reset().Set<float>("NewFuel", Fuel + FuelPerStep).Call(Fill.Tank); // stops at what the tank holds

		float Now = GetFuel(Fill.Tank);

		// An engine that runs burns some at the same time.
		if (!bLeft && Now >= Fuel + FuelPerStep * 0.9f)
			return false;

		LOG_INFO(LogDev, "Gas pump: {} went from {:.1f} to {:.1f}, {}.", Fill.Car->GetName(), Fill.Before, Now, bLeft ? "then it drove away" : Now > Fill.Before ? "full" : SetFuel.IsValid() ? "it takes no more" : "SetFuel isn't there");
		return true;
	}

	inline void Tick()
	{
		if (!Filling.empty())
			std::erase_if(Filling, IsDone);
	}
}
