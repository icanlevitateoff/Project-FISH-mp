#pragma once

// 26.x: reality augments. The game's own functions for offering, rolling and granting them all work on our server, but the
// blueprint that calls them at set times never does. So offer one from here: the first 100 seconds after the bus is done, then
// every 140 seconds (the rhythm of the timer on the player's screen), four in all. Off with -noaugments.

#include "reboot.h"
#include "animals26.h"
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
		int Filled = 0; // offers that got their choices
		int Failures = 0;
	};

	inline UObject* GetPart(AActor* Actor, const wchar_t* Path)
	{
		auto Class = FindObject<UClass>(Path);
		return Actor && Class ? (UObject*)Actor->GetComponentByClass(Class) : nullptr;
	}

	struct FChoice // the game's own, 0x28 bytes
	{
		UObject* Augment = nullptr;
		uint64 Tags[4]{};
	};

	struct FChoices
	{
		void* Data = nullptr;
		int Num = 0, Max = 0;
	};

	inline bool IsAugment(UObject* Object)
	{
		static auto AugmentClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerAugmentItemDefinition");
		int Index = -1;

		if ((uint64)Object < 0x10000 || (uint64)Object > 0x7FFFFFFFFFFF || (uint64)Object % 8 || !Animals26::Read((uint8*)Object + 0xC, &Index, sizeof(Index)) || Index < 0)
			return false;

		if (GetObjectByIndex(Index) != Object)
			return false;

		return AugmentClass ? Object->IsA(AugmentClass) : Object->ClassPrivate->GetName().find("Augment") != std::string::npos;
	}

	// The roll itself works, but its blueprint never hands the result on to the part that offers it. So do both here.
	inline bool Fill(AController* Controller, UObject* Granting)
	{
		auto Rolling = GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentDynamicRollPlayerComponent");

		if (!Rolling)
			Rolling = GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_DynamicRollPlayerComponent");

		UFunction* RollFn = nullptr;

		for (UStruct* Class = Rolling ? Rolling->ClassPrivate : nullptr; Class && !RollFn; Class = Class->GetSuperStruct())
			RollFn = FindObject<UFunction>(((UObject*)Class)->GetPathName() + ".AuthorityRollChoices");

		static auto SetFn = FindObject<UFunction>(L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem.AuthoritySetAvailableAugmentChoices");

		if (!RollFn || !SetFn || RollFn->GetPropertiesSize() != 0x28 || SetFn->GetPropertiesSize() != 0x10)
		{
			LOG_WARN(LogDev, "Augments: can't roll (roll {}, set {}).", RollFn ? RollFn->GetPropertiesSize() : -1, SetFn ? SetFn->GetPropertiesSize() : -1);
			return false;
		}

		struct
		{
			int Count = 2;
			int Pad = 0;
			FChoices Ignore;
			FChoices Result;
		} Roll;

		Rolling->ProcessEvent(RollFn, &Roll);
		static FChoice Offer[4];
		int Count = 0;

		auto Add = [&](UObject* Augment) {
			for (int i = 0; i < Count; ++i)
			{
				if (Offer[i].Augment == Augment)
					return;
			}

			if (Count < 4)
			{
				Offer[Count] = {};
				Offer[Count++].Augment = Augment;
			}
		};

		// How big one result is isn't known, so look for the augments in there, as pointers or as names.
		if (Roll.Result.Data && Roll.Result.Num > 0 && Roll.Result.Num <= 8)
		{
			std::vector<uint64> Values(Roll.Result.Num * 0x28 / 8, 0);

			if (Animals26::Read(Roll.Result.Data, Values.data(), Values.size() * 8))
			{
				for (auto Value : Values)
				{
					if (IsAugment((UObject*)Value))
						Add((UObject*)Value);
				}
			}

			if (!Count)
			{
				static auto ObjectClass = FindObject<UClass>(L"/Script/CoreUObject.Object");
				Animals26::FReader Reader;
				std::set<std::string> Paths;
				Reader.Scan(Roll.Result.Data, Values.size() * 8, 0, Paths);

				for (auto& Path : Paths)
				{
					auto Object = LoadObject<UObject>(Path, ObjectClass);

					if (IsAugment(Object))
						Add(Object);
				}
			}

			if (!Count)
			{
				std::string Text;

				for (size_t i = 0; i < Values.size() && i < 20; ++i)
					Text += std::format(" {:x}", Values[i]);

				LOG_WARN(LogDev, "Augments: no augments in the roll:{}.", Text);
			}
		}

		if (!Count)
		{
			LOG_WARN(LogDev, "Augments: the roll gave {} results, none of them usable.", Roll.Result.Num);
			return false;
		}

		FChoices Choices{ Offer, Count, Count };
		Granting->ProcessEvent(SetFn, &Choices);
		std::string Names;

		for (int i = 0; i < Count; ++i)
			Names += " " + Offer[i].Augment->GetName();

		LOG_INFO(LogDev, "Augments: {} can choose from:{}.", Controller->GetName(), Names);
		return true;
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
				static FLogBudget Budget{ 4 };

				if (Budget.Take())
					LOG_INFO(LogDev, "Augments: {} has {} choices, {} to pick.", Controller->GetName(), Choices, Pending);

				Player.CheckAt = 0;

				// One at a time: the next one comes once this one is picked.
				if (!Choices && Player.Filled < Player.Offers && Player.Failures < 5)
				{
					if (Fill(Controller, Granting))
						++Player.Filled;
					else
						++Player.Failures;
				}

				if (Player.Filled < Player.Offers)
					Player.CheckAt = Time + 5000;
			}

			if (Player.Offers >= MaxOffers || Time - MatchStart < FirstOffer + NextOffer * Player.Offers)
				continue;

			static auto GrantFn = FindObject<UFunction>(L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem.AuthorityGrantNewAugment");

			if (!GrantFn)
				continue;

			++Player.Offers;
			Player.CheckAt = Time + 2000;
			LOG_INFO(LogDev, "Augments: offering number {} to {}.", Player.Offers, Controller->GetName());
			Granting->ProcessEvent(GrantFn);
		}

		Controllers.Free();
	}
}
