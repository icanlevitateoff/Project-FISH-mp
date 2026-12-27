#pragma once

// 22.40 and up, server: a car that sinks throws everybody out and is gone a little later. The game has that (OnWaterTooDeep), but nothing in
// this exe calls it on our server, so measure how deep the driven cars are ourselves. (-nosinking turns it off.)

#include "reboot.h"
#include "fishbots.h"
#include "carbody26.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace Sink26
{
	struct FCar
	{
		int Index = -1;
		ULONGLONG Next = 0, DeepSince = 0, SunkAt = 0;
	};

	inline std::map<AActor*, FCar> Cars;

	// How far a place is below the surface of the water there, in cm; negative when there is none or it's above it.
	inline double GetDepth(AActor* Car, const FVector& At, int& NumFound)
	{
		static FishBots::FnCall Overlap("/Script/Engine.KismetSystemLibrary.SphereOverlapActors"), GetComponent("/Script/Water.WaterBody.GetWaterBodyComponent"),
			Surface("/Script/Water.WaterBodyComponent.GetWaterSurfaceInfoAtLocation");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		static auto WaterClass = FindObject<UClass>(L"/Script/Water.WaterBody");
		static bool bUsable = Overlap.IsValid() && GetComponent.IsValid() && Surface.IsValid() && Library && WaterClass;
		static bool bLogged = false;
		double Deepest = -1;
		NumFound = 0;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "Sinking: the water's functions: {} {} {}, class {}.", Overlap.IsValid(), GetComponent.IsValid(), Surface.IsValid(), WaterClass != nullptr);
		}

		if (!bUsable)
			return Deepest;

		// Every kind of object, as it isn't known which kind the water is.
		static TArray<uint8> Kinds;

		if (Kinds.Num() == 0)
		{
			for (int i = 0; i < 16; ++i)
				Kinds.Add((uint8)i);
		}

		static int OutOffset = Overlap.Offset("OutActors");

		if (OutOffset == -1)
			return Deepest;

		Overlap.Reset().Set<UObject*>("WorldContextObject", Car).Set<FVector>("SpherePos", At).Set("SphereRadius", 100.f).Set("ObjectTypes", Kinds)
			.Set<UClass*>("ActorClassFilter", WaterClass).Call(Library);

		auto& Found = *(TArray<AActor*>*)(Overlap.Params.data() + OutOffset);
		NumFound = Found.Num();

		for (int i = 0; i < Found.Num(); ++i)
		{
			auto Body = Found.at(i);

			if (!Body || !GetComponent.Reset().Call(Body))
				continue;

			auto Component = GetComponent.Get<UObject*>("ReturnValue", nullptr);

			if (!Component)
				continue;

			Surface.Reset().Set<FVector>("InLocation", At).Set<bool>("bIncludeDepth", false).Call(Component);
			Deepest = (std::max)(Deepest, (double)(Surface.Get<FVector>("OutWaterSurfaceLocation", At).Z - At.Z));
		}

		Found.Free();
		return Deepest;
	}

	inline float GetSetting(AActor* Car, const std::string& Name, float Least, float Default)
	{
		int Offset = Car->GetOffset(Name, false);
		float Value = Offset != -1 ? Car->Get<float>(Offset) : 0.f;
		return Value >= Least && Value < 10000.f ? Value : Default;
	}

	template <typename T>
	inline void TickUnguarded(T* Driver)
	{
		static FishBots::FnCall TooDeep("/Script/FortniteGame.FortAthenaVehicle.OnWaterTooDeep"), Eject("/Script/FortniteGame.FortAthenaVehicle.EjectAllPlayers");
		static FLogBudget Budget{ 60 }, NoWater{ 10 };
		auto Time = GetTickCount64();
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? Cast<AFortPlayerControllerAthena>(Connections.at(i)->GetPlayerController()) : nullptr;
			auto Pawn = Controller ? Controller->GetPawn() : nullptr;
			auto Car = Pawn ? CarBody26::GetCar(Pawn) : nullptr;

			if (!Car)
				continue;

			auto& State = Cars[Car];

			if (State.Index != Car->InternalIndex)
			{
				State = {};
				State.Index = Car->InternalIndex;
			}

			if (Time < State.Next)
				continue;

			State.Next = Time + 250;

			// It sank and somebody still sits in it.
			if (State.SunkAt)
			{
				if (Time - State.SunkAt >= 500)
				{
					State.SunkAt = Time;
					Eject.Reset().Call(Car);

					if (Budget.Take())
						LOG_INFO(LogDev, "Sinking: {} still sat in {}, asked again; now in {}.", Pawn->GetName(), Car->GetName(), CarBody26::GetCar(Pawn) ? "the car" : "nothing");
				}

				continue;
			}

			int NumFound = 0;
			double Depth = GetDepth(Car, Car->GetActorLocation(), NumFound);
			float Most = GetSetting(Car, "MaxWaterDepth", 10.f, 150.f), Delay = GetSetting(Car, "WaterSubmergedDelay", 0.1f, 1.f);

			if (Depth < Most)
			{
				if (Car->GetActorLocation().Z < -100 && !NumFound && NoWater.Take())
					LOG_INFO(LogDev, "Sinking: {} is at height {:.0f}, but no water was found there.", Car->GetName(), Car->GetActorLocation().Z);

				if (Depth > 0 && Budget.Take())
					LOG_INFO(LogDev, "Sinking: {} is {:.0f} cm deep in {} waters, {:.0f} is too deep.", Car->GetName(), Depth, NumFound, Most);

				State.DeepSince = 0;
				continue;
			}

			if (!State.DeepSince)
				State.DeepSince = Time;

			if (Time - State.DeepSince < (ULONGLONG)(Delay * 1000.f))
				continue;

			State.SunkAt = Time;
			(TooDeep.IsValid() ? TooDeep : Eject).Reset().Call(Car);

			if (Budget.Take())
				LOG_INFO(LogDev, "Sinking: {} was {:.0f} cm deep ({:.0f} is too deep) for {:.1f} s, so everybody gets out; {} is now in {}.", Car->GetName(), Depth, Most, Delay,
					Pawn->GetName(), CarBody26::GetCar(Pawn) ? "the car" : "nothing");
		}
	}

	template <typename T>
	inline void Tick(T* Driver)
	{
		static bool bOff = !CarBody26::IsSupported() || std::string(GetCommandLineA()).find("-nosinking") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void* Context) { TickUnguarded((T*)Context); }, Driver, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Sinking: caught a crash at exe+0x{:x}, so cars don't throw anybody out in water any more this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
