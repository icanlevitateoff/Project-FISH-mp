#pragma once

// 22.40 and up: after a ride in a car, tactical sprint gets cancelled and mantling fails for the rest of the match (FISH, 26.30, 31 December).
// Our server takes players out of cars itself (carbody26.h), so what the game would do on the way out may be missing. This remembers what
// ran on a player before the ride and, two seconds after it, ends what the car left behind: running abilities and lasting effects that
// name a vehicle. Whatever else is new is only written down. Log lines start with "After ride:"; -noafterride turns it off.

#include "reboot.h"
#include "carbody26.h"
#include "fishbots.h"
#include "hidingprop26.h"
#include "leafpile26.h"
#include "selftest.h"
#include "slowheal28.h"
#include <format>
#include <map>
#include <set>
#include <string>

namespace AfterRide26
{
	struct FPlayer
	{
		int Index = -1; // of the ability system
		int PawnIndex = -1;
		std::set<int> Running;        // abilities before the ride, by handle
		std::set<std::string> Effects;
		bool bRides = false;
		ULONGLONG LeftAt = 0;
		int Looks = 0;
		std::string Car;
	};

	inline bool IsVehicle(const std::string& Name)
	{
		return Name.find("Vehicle") != std::string::npos || Name.find("Passenger") != std::string::npos || Name.find("DriverSeat") != std::string::npos;
	}

	inline void Remember(FPlayer& Player, UObject* ASC)
	{
		Player.Running.clear();
		Player.Effects.clear();

		for (auto& Ability : HidingProp26::GetRunning(ASC, ""))
			Player.Running.insert(Ability.Handle);

		for (auto& Effect : SlowHeal28::GetEffects(ASC))
			Player.Effects.insert(Effect.Text);
	}

	// First it's asked to stop, and if it still runs a second later it is ended.
	inline void CleanUp(FPlayer& Player, UObject* ASC, UObject* Pawn)
	{
		static FLogBudget Budget{ 30 };
		std::string Ended, Removed, New;

		for (auto& Ability : HidingProp26::GetRunning(ASC, ""))
		{
			bool bOld = Player.Running.contains(Ability.Handle);

			if (!IsVehicle(Ability.Name))
			{
				if (!bOld)
					New += " " + Ability.Name;

				continue;
			}

			// One that ran before the ride belongs to every player, and isn't what the ride left behind.
			if (bOld)
			{
				New += " " + Ability.Name + " (also before the ride)";
				continue;
			}

			for (auto Instance : Ability.Instances)
			{
				if (Player.Looks > 1)
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_EndAbility").Call(Instance);
				else
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Instance);
			}

			Ended += std::format(" {} ({} running)", Ability.Name, Ability.Instances.size());
		}

		for (auto& Effect : SlowHeal28::GetEffects(ASC))
		{
			if (Player.Effects.contains(Effect.Text))
				continue;

			if (Effect.Duration < 0.f && IsVehicle(Effect.Text))
			{
				SlowHeal28::RemoveEffect(ASC, Effect.Definition);
				Removed += " " + Effect.Text;
			}
			else
				New += std::format(" {} ({:.1f} s)", Effect.Text, Effect.Duration);
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "After ride: look {} at {}, out of {}: {}{}, took away{}, also new:{}.", Player.Looks, Pawn->GetName(), Player.Car, Player.Looks > 1 ? "ended" : "cancelled",
				Ended.empty() ? " nothing" : Ended, Removed.empty() ? " nothing" : Removed, New.empty() ? " nothing" : New);
	}

	inline void Look(UObject* Controller)
	{
		static std::map<UObject*, FPlayer> Players; // by ability system, only compared
		auto Pawn = SelfTest::GetObjectProp(Controller, "Pawn");
		auto State = SelfTest::GetObjectProp(Controller, "PlayerState");
		auto ASC = State ? SelfTest::GetObjectProp(State, "AbilitySystemComponent") : nullptr;

		if (!Pawn || !ASC)
			return;

		LeafPile26::Look(ASC, Pawn);
		auto& Player = Players[ASC];

		if (Player.Index != ASC->InternalIndex || Player.PawnIndex != Pawn->InternalIndex)
		{
			Player = {};
			Player.Index = ASC->InternalIndex;
			Player.PawnIndex = Pawn->InternalIndex;
		}

		auto Time = GetTickCount64();

		if (auto Car = CarBody26::GetCar(Pawn))
		{
			Player.bRides = true;
			Player.LeftAt = 0;
			Player.Car = Car->GetName();
			return;
		}

		if (Player.bRides)
		{
			Player.bRides = false;
			Player.LeftAt = Time;
			Player.Looks = 0;
		}

		if (!Player.LeftAt)
		{
			Remember(Player, ASC);
			return;
		}

		// Getting out is an ability too, so it gets a moment.
		if (Time - Player.LeftAt < 2000 + Player.Looks * 1000ull)
			return;

		++Player.Looks;
		CleanUp(Player, ASC, Pawn);

		if (Player.Looks >= 3)
			Player.LeftAt = 0;
	}

	template <typename T>
	inline void Tick(T* Driver)
	{
		static bool bOff = !HasServerFixes() || std::string(GetCommandLineA()).find("-noafterride") != std::string::npos;
		static ULONGLONG Next = 0;

		if (bOff || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 500;
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			UObject* Controller = Connections.at(i) ? (UObject*)Connections.at(i)->GetPlayerController() : nullptr;
			void* Address = nullptr;

			if (Controller && !FishBots::RunGuarded([](void* Context) { Look((UObject*)Context); }, Controller, &Address))
			{
				bOff = true;
				LOG_ERROR(LogDev, "After ride: caught a crash at exe+0x{:x}; off until the server restarts.", __int64(Address) - __int64(GetModuleHandleW(0)));
				return;
			}
		}
	}
}
