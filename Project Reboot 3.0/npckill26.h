#pragma once

// 26.30: the "eliminated" message when a player kills one of the game's characters (named ones, henchmen, bosses). The kill isn't
// counted (FISH, 26 December). The message shows the name on the character's player state, so they get their own name first.

#include "reboot.h"
#include "fishbots.h"
#include "FortPlayerPawn.h"
#include "FortPlayerStateAthena.h"
#include "GameModeBase.h"
#include "KismetTextLibrary.h"
#include <list>
#include <map>
#include <string>

namespace NpcKill26
{
	struct FHit
	{
		int VictimIndex = -1;
		AFortPlayerStateAthena* Killer = nullptr;
		AFortPlayerStateAthena* Victim = nullptr;
		int KillerStateIndex = -1, VictimStateIndex = -1;
		float At = 0.f;
	};

	inline std::map<AFortPawn*, FHit> Hits; // the last player who hit a character

	inline std::wstring ReadText(UObject* Object, const char* Property)
	{
		int Offset = Object ? Object->GetOffset(Property, false) : -1;

		if (Offset == -1)
			return L"";

		auto Text = UKismetTextLibrary::Conv_TextToString(Object->Get<FText>(Offset));
		return Text.Data.Data && Text.Data.Num() > 1 ? std::wstring(Text.Data.Data) : L"";
	}

	// Called once for each character. Its outfit has the name, unless its controller has a special one.
	inline void SetName(APawn* Pawn, UObject* Character)
	{
		static FLogBudget Budget{ 40 };
		static std::list<std::wstring> Kept; // the game's text points here
		auto Controller = Pawn->GetController();
		auto State = (AFortPlayerStateAthena*)Pawn->GetPlayerState();
		auto GameMode = (AGameModeBase*)GetWorld()->GetGameMode();

		if (!Controller || !State || !GameMode || !State->IsA(AFortPlayerStateAthena::StaticClass()))
		{
			if (Budget.Take())
				LOG_WARN(LogDev, "Character kills: {} gets no name (controller {}, player state {}).", Pawn->GetName(), Controller != nullptr, State ? State->GetName() : "none");

			return;
		}

		int SettingsOffset = ((UObject*)Controller)->GetOffset("NameSettings", false);
		auto Settings = SettingsOffset != -1 ? ((UObject*)Controller)->Get<UObject*>(SettingsOffset) : nullptr;
		auto Name = ReadText(Settings, "OverrideName");

		for (auto Property : { "ItemName", "DisplayName" })
		{
			if (Name.empty())
				Name = ReadText(Character, Property);
		}

		if (Name.empty())
			Name = L"Henchman";

		Kept.push_back(Name);
		FishBots::Ids::ShowName(State);
		GameMode->ChangeName(Controller, Kept.back().c_str(), true);
		State->OnRep_PlayerName();

		if (Budget.Take())
			LOG_INFO(LogDev, "Character kills: {} ({}) is called {}.", Pawn->GetName(), Character ? Character->GetName() : "no outfit", State->GetPlayerName().ToString());
	}

	inline bool IsLive(UObject* Object, int Index)
	{
		return Object && FishBots::IsLive(Object, Index);
	}

	// Every hit on a pawn, by anybody.
	inline void OnHit(AFortPawn* Shooter, AFortPawn* Victim)
	{
		if (!Shooter || !Victim || Shooter == Victim || Fortnite_Version != 26.30 && !Is2800() || FishBots::FindBotByPawn(Shooter) || FishBots::FindBotByPawn(Victim))
			return;

		auto Killer = (AFortPlayerStateAthena*)((APawn*)Shooter)->GetPlayerState(), State = (AFortPlayerStateAthena*)((APawn*)Victim)->GetPlayerState();

		if (!Killer || !State || Killer == State)
			return;

		Hits[Victim] = { Victim->InternalIndex, Killer, State, Killer->InternalIndex, State->InternalIndex, FishBots::Now() };
	}

	// A character died (npcloot26.h).
	inline void OnDeath(AFortPawn* Pawn)
	{
		static FLogBudget Budget{ 60 };

		if (!Pawn->IsA(AFortPlayerPawn::StaticClass())) // animals
			return;

		auto Found = Hits.find(Pawn);
		FHit Hit = Found != Hits.end() && Found->second.VictimIndex == Pawn->InternalIndex ? Found->second : FHit{};
		float Time = FishBots::Now();

		if (Found != Hits.end())
			Hits.erase(Found);

		// Rockets and grenades don't say who they hit.
		if (!Hit.Killer || Time - Hit.At > 2.f)
		{
			auto At = Pawn->GetActorLocation();

			for (auto& Blast : FishBots::Blasts::Recent)
			{
				if (!Blast.bHasPlace || Time - Blast.Time > 1.5f || FishBots::Dist3D(Blast.Where, At) > 900 || !IsLive(Blast.Pawn, Blast.PawnIndex) || Blast.Pawn == Pawn)
					continue;

				OnHit(Blast.Pawn, Pawn);

				if (auto Again = Hits.find(Pawn); Again != Hits.end())
				{
					Hit = Again->second;
					Hits.erase(Again);
				}
			}
		}

		bool bKnown = Hit.Killer && Time - Hit.At < 30.f && IsLive(Hit.Killer, Hit.KillerStateIndex) && IsLive(Hit.Victim, Hit.VictimStateIndex);

		if (bKnown)
			Hit.Killer->ClientReportKill(Hit.Victim); // only the message: no score goes up

		if (Budget.Take())
			LOG_INFO(LogDev, "Character kills: {} died, {}.", Pawn->GetName(), bKnown ? std::format("{} sees that {} was eliminated", Hit.Killer->GetPlayerName().ToString(), Hit.Victim->GetPlayerName().ToString())
				: "no player to tell");
	}
}
