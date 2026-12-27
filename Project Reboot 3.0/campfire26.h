#pragma once

// 22.40 and up: standing on a lit campfire didn't burn you (FISH, 25.30, 27 December). The game's own fire (Curie) has to stay off on
// the server, so the burn is ours: 5 a second within 1 m of the middle. Those numbers are a guess. ("Campfire:" lines, -nocampfire)

#include "reboot.h"
#include "FortPawn.h"
#include "FortPlayerControllerAthena.h"
#include "GameplayStatics.h"
#include <cmath>
#include <string>
#include <vector>

namespace Campfire26
{
	constexpr float BurnPerSecond = 5.f;
	constexpr double BurnReach = 100;

	// The campfire's blueprint keeps this number, which players are told of.
	inline bool IsLit(AActor* Fire)
	{
		int Offset = Fire->GetOffset("LitRepBool", false); // several blueprints have it, each at its own place
		return Offset != -1 && Fire->Get<int>(Offset) != 0;
	}

	inline void Burn(AFortPawn* Pawn, AActor* Fire)
	{
		static auto ForceKillFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.ForceKill");
		static FLogBudget Budget{ 30 };
		float Health = Pawn->GetHealth(), Shield = Pawn->GetShield();

		if (Health <= 0.f)
			return;

		float FromShield = (std::min)(Shield, BurnPerSecond), Left = Health - (BurnPerSecond - FromShield);

		if (Budget.Take())
			LOG_INFO(LogDev, "Campfire: {} stands on {}, health {:.0f} > {:.0f}, shield {:.0f}.", Pawn->GetName(), Fire->GetName(), Health, (std::max)(Left, 0.f), Shield - FromShield);

		if (FromShield > 0.f)
			Pawn->SetShield(Shield - FromShield);

		if (Left > 0.f)
			Pawn->SetHealth(Left);
		else if (ForceKillFn)
		{
			struct { FGameplayTag DeathReason; AController* KillerController; AActor* KillerActor; } Params{};
			Pawn->ProcessEvent(ForceKillFn, &Params);
		}
	}

	// Once a second for every player.
	inline void Tick(AFortPlayerControllerAthena* Controller)
	{
		static bool bOff = !HasServerFixes() || std::string(GetCommandLineA()).find("-nocampfire") != std::string::npos;
		static auto GameplayActorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActor");
		static std::vector<std::pair<AActor*, int>> Fires;
		static ULONGLONG NextLook = 0;
		auto Pawn = bOff ? nullptr : Controller->GetMyFortPawn();

		if (!Pawn || !GameplayActorClass)
			return;

		if (GetTickCount64() >= NextLook) // they come and go with the map
		{
			NextLook = GetTickCount64() + 5000;
			Fires.clear();
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), GameplayActorClass);
			UObject* LastClass = nullptr;
			bool bLast = false;

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);

				if (!Actor)
					continue;

				if ((UObject*)Actor->ClassPrivate != LastClass)
				{
					LastClass = (UObject*)Actor->ClassPrivate;
					bLast = LastClass->GetName().find("EnvCampFire") != std::string::npos;
				}

				if (bLast)
					Fires.push_back({ Actor, Actor->InternalIndex });
			}

			Actors.Free();
		}

		auto At = Pawn->GetActorLocation();

		for (auto& [Fire, Index] : Fires)
		{
			if (GetObjectByIndex(Index) != Fire || Fire->IsActorBeingDestroyed())
				continue;

			auto To = Fire->GetActorLocation();
			double Up = At.Z - To.Z; // the pawn's place is its middle, about 96 above its feet

			if (std::hypot((double)(At.X - To.X), (double)(At.Y - To.Y)) > BurnReach || Up < -50 || Up > 180 || !IsLit(Fire))
				continue;

			Burn(Pawn, Fire);
			return;
		}
	}
}
