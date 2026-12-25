#pragma once

// 26.30: damage to a car that crashes. The game only works this out on a real server, which this exe can't be, and our server
// doesn't drive the car anyway: it's put where the driver's game says it is. So look at the speed the driver's game sends, and
// when a car loses a lot of it at once, damage it. (-nocrashdamage turns it off.)

#include "reboot.h"
#include "fishbots.h"
#include "vehicles.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <utility>

namespace CarCrash26
{
	// Our own numbers, the game's aren't known: braking doesn't get to 35 km/h within the window.
	constexpr ULONGLONG Window = 300, Pause = 1000; // ms
	constexpr double LeastKmH = 35.0, DamagePerKmH = 1.0, MostDamage = 120.0;

	struct FCar
	{
		int Index = -1;
		std::deque<std::pair<ULONGLONG, FVector>> Speeds;
		ULONGLONG LastCrash = 0;
	};

	inline std::map<AActor*, FCar> Cars;

	inline float GetHealth(AActor* Car)
	{
		static FishBots::FnCall Call("/Script/FortniteGame.FortAthenaVehicle.GetVehicleHealth");
		return Call.IsValid() && Call.Reset().Call(Car) ? Call.Get<float>("ReturnValue", -1.f) : -1.f;
	}

	inline void Damage(AActor* Car, float Amount, double KmH)
	{
		static FishBots::FnCall Apply("/Script/Engine.GameplayStatics.ApplyDamage");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__GameplayStatics");
		static FLogBudget Budget{ 40 };
		float Before = GetHealth(Car);

		if (Apply.IsValid() && Library)
			Apply.Reset().Set<UObject*>("DamagedActor", Car).Set("BaseDamage", Amount).Set<UObject*>("DamageCauser", Car).Call(Library);

		float After = GetHealth(Car);
		const char* How = "the game's way";

		if (After >= Before && Before > 1.f) // that did nothing, so lower the number itself, but not to 0: that wouldn't blow it up
		{
			int SetOffset = Car->GetOffset("HealthSet", false);
			auto Set = SetOffset != -1 ? Car->Get<UObject*>(SetOffset) : nullptr;
			int Offset = Set ? Set->GetOffset("Health", false) : -1;
			How = "couldn't";

			if (Offset != -1)
			{
				float Value = (std::max)(Before - Amount, 1.f);
				Set->Get<float>(Offset + 0x8) = Value; // FGameplayAttributeData: BaseValue, CurrentValue
				Set->Get<float>(Offset + 0xC) = Value;
				After = GetHealth(Car);
				How = "set directly";
			}
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "Car crash: {} lost {:.0f} km/h at once, damage {:.0f}, health {:.0f} > {:.0f} ({}).", Car->GetName(), KmH, Amount, Before, After, How);
	}

	inline void OnDriven(AActor* Car, const FVector& Velocity)
	{
		auto Time = GetTickCount64();
		double Now = std::hypot((double)Velocity.X, (double)Velocity.Y);

		if (!(Now < 20000)) // not a number either
			return;

		auto& State = Cars[Car];

		if (State.Index != Car->InternalIndex)
			State = { Car->InternalIndex };

		std::erase_if(State.Speeds, [&](const auto& Speed) { return Time - Speed.first > Window; });
		double Before = 0, Change = 0;

		for (auto& [At, Speed] : State.Speeds)
		{
			double Length = std::hypot((double)Speed.X, (double)Speed.Y);

			if (Length > Before)
			{
				Before = Length;
				Change = std::hypot((double)(Speed.X - Velocity.X), (double)(Speed.Y - Velocity.Y));
			}
		}

		State.Speeds.push_back({ Time, Velocity });
		double KmH = Change * 0.036; // from cm/s

		// A turn or a slide changes the direction, a crash takes the speed too.
		if (KmH < LeastKmH || Before - Now < Change * 0.5 || Time - State.LastCrash < Pause)
			return;

		State.LastCrash = Time;
		State.Speeds.clear();
		Damage(Car, (float)(std::min)((KmH - LeastKmH) * DamagePerKmH + 10.0, MostDamage), KmH);
	}

	inline void Install()
	{
		if (std::abs(Fortnite_Version - 26.30) < 0.001 && std::string(GetCommandLineA()).find("-nocrashdamage") == std::string::npos)
			OnVehicleDriven = OnDriven;
	}
}
