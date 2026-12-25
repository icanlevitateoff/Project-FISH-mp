#pragma once

// 26.x: reality augments. The game's own functions for offering, rolling and granting them all work on our server, but the
// blueprint that calls them at set times never does. So offer one from here: the first 100 seconds after the bus is done, then
// every 140 seconds (the rhythm of the timer on the player's screen), four in all. Off with -noaugments.

#include "reboot.h"
#include "bytecodedump26.h"
#include "finder.h"
#include "ActorComponent.h"
#include "Controller.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
#include <map>
#include <string>

namespace Augments26
{
	constexpr int MaxOffers = 4;
	constexpr ULONGLONG FirstOffer = 100000, NextOffer = 140000; // ms

	struct FPlayer
	{
		int Index = -1;
		int Offers = 0;
		ULONGLONG CheckAt = 0; // whether an offer brought any choices
		bool bRolled = false;
	};

	inline bool CallRoll(void (*Roll)(UObject*, bool), UObject* Granting)
	{
		__try
		{
			Roll(Granting, false);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline UObject* GetPart(AActor* Actor, const wchar_t* Path)
	{
		auto Class = FindObject<UClass>(Path);
		return Actor && Class ? (UObject*)Actor->GetComponentByClass(Class) : nullptr;
	}

	// Once: which of the parts are there.
	inline void LogParts(AController* Controller)
	{
		static bool bDone = false;

		if (bDone)
			return;

		bDone = true;
		auto State = (AActor*)Controller->GetPlayerState();
		auto Name = [](UObject* Part) { return Part ? Part->GetName() : std::string("missing"); };
		auto System = GetPart(State, L"/Script/PlayerAugmentsCodeRuntime.FortBattleRoyalePlayerAugmentSystem");

		LOG_INFO(LogDev, "Augments: granting {}, rolling {}, persistence {}, player's list {}, timer {}.",
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem")),
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentDynamicRollPlayerComponent")),
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_PlayerAugmentPersistence")),
			Name(GetPart(State, L"/Script/PlayerAugmentsCodeRuntime.FortPlayerStateComponent_PlayerAugmentSystem")), Name(System));

		if (System)
			BytecodeDump26::DumpClass(System, true); // its script has the real timer. In the lobby, where a short pause is fine.
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0, MatchStart = 0;
		static std::map<AActor*, FPlayer> Players;
		static bool bOff = std::string(GetCommandLineA()).find("-noaugments") != std::string::npos;
		auto Time = GetTickCount64();

		if (std::abs(Fortnite_Version - 26.30) > 0.001 || bOff || Time < Next)
			return;

		Next = Time + 1000;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		if (!MatchStart && GameState->GetGamePhase() == EAthenaGamePhase::SafeZones)
			MatchStart = Time;

		static auto ControllerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ControllerClass);

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);

			if (!Controller || !Controller->GetPawn())
				continue;

			LogParts(Controller);

			if (!MatchStart || GameState->GetGamePhase() != EAthenaGamePhase::SafeZones)
				continue;

			auto Granting = GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem");

			if (!Granting)
				continue;

			static int ChoicesOffset = Granting->GetOffset("ReplicatedAugmentChoices", false);
			static int PendingOffset = Granting->GetOffset("ReplicatedNumPendingAugmentsToGrant", false);
			auto& Player = Players[Controller];

			if (ChoicesOffset == -1 || PendingOffset == -1)
				continue;

			if (Player.Index != Controller->InternalIndex)
			{
				Player = {};
				Player.Index = Controller->InternalIndex;
			}

			int Choices = *(int*)((uint8*)Granting + ChoicesOffset + 8);
			int Pending = Granting->Get<uint8>(PendingOffset);

			if (Player.CheckAt && Time >= Player.CheckAt)
			{
				LOG_INFO(LogDev, "Augments: {} has {} choices, {} to pick.", Controller->GetName(), Choices, Pending);

				// The part that rolls should have heard of it. If it didn't, ask for a roll directly.
				if (!Choices && Pending && !Player.bRolled)
				{
					Player.bRolled = true;
					Player.CheckAt = Time + 2000;
					bool bRan = CallRoll((void (*)(UObject*, bool))RvaOnBuild(26.30, 0x9A9F248), Granting);
					LOG_INFO(LogDev, "Augments: asked for a roll, {}.", bRan ? "it ran" : "it crashed");
				}
				else
					Player.CheckAt = 0;
			}

			if (Player.Offers >= MaxOffers || Time - MatchStart < FirstOffer + NextOffer * Player.Offers)
				continue;

			static auto GrantFn = FindObject<UFunction>(L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem.AuthorityGrantNewAugment");

			if (!GrantFn)
				continue;

			++Player.Offers;
			Player.bRolled = false;
			Player.CheckAt = Time + 2000;
			LOG_INFO(LogDev, "Augments: offering number {} to {}.", Player.Offers, Controller->GetName());
			Granting->ProcessEvent(GrantFn);
		}

		Controllers.Free();
	}
}
