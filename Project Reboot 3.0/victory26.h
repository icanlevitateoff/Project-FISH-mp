#pragma once

// 26.x match end. The game mode's own "remove from alive players" code, which finds the winner, isn't in the 26.30 exe, so
// a match went on forever. When one team is left after the bus, name the winner, move to the EndGame phase and tell the
// winning players.

#include "reboot.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "FortPlayerStateAthena.h"
#include "FortPlayerControllerAthena.h"
#include "fishbots.h"
#include "KismetTextLibrary.h"
#include "selftest.h"
#include "storm26.h"
#include <set>
#include <vector>

namespace Victory26
{
	struct FContender
	{
		AFortPlayerStateAthena* PlayerState;
		int32 Index;
		APawn* Pawn;
		AFortPlayerControllerAthena* Player; // null for a bot
	};

	inline bool bEnded = false;
	inline std::string WinnerName;

	inline bool IsLive(UObject* Object, int32 Index)
	{
		auto Item = Object ? GetItemByIndex(Index) : nullptr;
		return Item && Item->Object == Object;
	}

	// Everyone still in the match. Teams: the players' teams, and each bot on its own.
	inline std::vector<FContender> GetContenders(AFortGameModeAthena* GameMode, int& Teams)
	{
		std::vector<FContender> Result;
		std::set<int> PlayerTeams;
		auto& AlivePlayers = GameMode->GetAlivePlayers();

		for (int i = 0; i < AlivePlayers.Num(); ++i)
		{
			auto Player = AlivePlayers.at(i);

			if (!Player || Player->IsActorBeingDestroyed())
				continue;

			auto PlayerState = Cast<AFortPlayerStateAthena>(Player->GetPlayerState());

			if (!PlayerState)
				continue;

			Result.push_back({ PlayerState, PlayerState->InternalIndex, Player->GetPawn(), Player });
			PlayerTeams.insert(PlayerState->GetTeamIndex());
		}

		Teams = (int)PlayerTeams.size();

		for (auto Bot : FishBots::AllBots)
		{
			if (!Bot->IsAlive() || !Bot->PlayerState)
				continue;

			Result.push_back({ Bot->PlayerState, Bot->PlayerState->InternalIndex, Bot->Pawn, nullptr });
			Teams++;
		}

		return Result;
	}

	inline void SetPlace(AFortPlayerStateAthena* PlayerState, int Place)
	{
		static int PlaceOffset = PlayerState->GetOffset("Place", false);

		if (PlaceOffset == -1)
			return;

		PlayerState->Get<int>(PlaceOffset) = Place;

		if (auto Fn = PlayerState->FindFunction("OnRep_Place"))
			PlayerState->ProcessEvent(Fn);

		PlayerState->ForceNetUpdate();
	}

	// For a player who just died: everyone still alive placed better. Call it once the player is off the alive list.
	inline void PlaceDeadPlayer(AFortGameModeAthena* GameMode, AFortPlayerStateAthena* PlayerState)
	{
		int Teams = 0;
		GetContenders(GameMode, Teams);
		SetPlace(PlayerState, Teams + 1);
		LOG_INFO(LogDev, "Victory: {} placed {}.", PlayerState->GetPlayerName().ToString(), Teams + 1);
	}

	inline void EndMatch(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, UObject* PhaseLogic, const std::vector<FContender>& Winners, float Time)
	{
		bEnded = true;
		Storm26::bStopped = true;

		if (!Winners.empty())
		{
			auto Winner = Winners[0].PlayerState;
			WinnerName = Winner->GetPlayerName().ToString();
			LOG_INFO(LogDev, "Victory: {} ({}) wins the match.", Winner->GetPlayerName().ToString(), Winners[0].Player ? "player" : "bot");

			for (auto& Contender : Winners)
				SetPlace(Contender.PlayerState, 1);

			int StateOffset = GameState->GetOffset("WinningPlayerState", false), TeamOffset = GameState->GetOffset("WinningTeam", false);

			if (StateOffset != -1)
				GameState->Get<UObject*>(StateOffset) = Winner;

			if (TeamOffset != -1)
				GameState->Get<int>(TeamOffset) = Winner->GetTeamIndex();

			for (auto Name : { "OnRep_WinningPlayerState", "OnRep_WinningTeam" })
			{
				if (auto Fn = GameState->FindFunction(Name))
					GameState->ProcessEvent(Fn);
			}
		}
		else
			LOG_INFO(LogDev, "Victory: nobody is left, the match ends without a winner.");

		if (int Offset = GameState->GetOffset("EndGameStartTime", false); Offset != -1)
			GameState->Get<float>(Offset) = Time;

		GameState->ForceNetUpdate();

		for (auto& Contender : Winners)
		{
			if (!Contender.Player)
				continue;

			// FinisherPawn, FinishingWeapon, DeathCause: the last elimination, only used for the effects.
			for (auto Name : { "ClientNotifyWon", "ClientNotifyTeamWon" })
			{
				struct { UObject* FinisherPawn; UObject* FinishingWeapon; uint8 DeathCause; uint8 Pad[15]; } Params{ Contender.Pawn, nullptr, 0 };

				if (auto Fn = Contender.Player->FindFunction(Name))
					Contender.Player->ProcessEvent(Fn, &Params);
				else
					LOG_WARN(LogDev, "Victory: no {} on the player's controller.", Name);
			}
		}

		// 26.30: UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetGamePhase.
		if (auto SetPhase = RvaOnBuild(26.30, 0x8D15B1C) | KnownAddresses::Get("SetGamePhase"); SetPhase && PhaseLogic)
			((void (*)(UObject*, uint8))SetPhase)(PhaseLogic, (uint8)EAthenaGamePhase::EndGame);

		LOG_INFO(LogDev, "Victory: GamePhase now {}.", (int)GameState->GetGamePhase());
	}

	// The game ends the match itself once no real player is alive, whoever of our bots still plays: on 28.00 its "remove from alive
	// players" (exe+0x84EAAC4) calls GameMode.EndMatch, and the match state becomes WaitingPostMatch. A dead player's game then
	// says "Cannot follow, GameState in EndGame phase" and hides the Spectate button (30 December). So the match goes on until the
	// bots are done too, and Tick below ends it.
	inline void (*GameEndMatchOriginal)(AFortGameModeAthena* GameMode) = nullptr;

	inline void GameEndMatchHook(AFortGameModeAthena* GameMode)
	{
		int Bots = bEnded ? 0 : FishBots::CountAliveBots();

		if (Bots > 0)
		{
			static FLogBudget Budget{ 5 };

			if (Budget.Take())
				LOG_INFO(LogDev, "Victory: the game wants to end the match, but {} bots are still playing. It goes on.", Bots);

			return;
		}

		LOG_INFO(LogDev, "Victory: the game ends the match.");
		GameEndMatchOriginal(GameMode);
	}

	// The numbers players see. The game takes its own bots off them, but it can miss one: the screen said 2 alive after a bot had
	// won (12:59 on 25 December). When they are wrong twice in a row, set them right.
	inline void CheckCounts(AFortGameStateAthena* GameState, const std::vector<FContender>& Contenders, int Teams)
	{
		static int Wrong = 0;
		static int BotsLeftOffset = GameState->GetOffset("PlayerBotsLeft", false);

		if (BotsLeftOffset == -1)
			return;

		int Bots = 0, Players = 0;

		for (auto& Contender : Contenders)
			++(Contender.Player ? Players : Bots);

		for (auto Bot : FishBots::AllBots) // bots we counted as players
			Players += Bot->IsAlive() && Bot->PlayerState && Bot->bInPlayersLeft;

		auto& BotsLeft = GameState->Get<int>(BotsLeftOffset);
		auto& PlayersLeft = GameState->GetPlayersLeft();
		auto& TeamsLeft = GameState->GetTeamsLeft();

		if (BotsLeft == Bots && PlayersLeft == Players && TeamsLeft == Teams)
		{
			Wrong = 0;
			return;
		}

		if (++Wrong < 2) // a death may be halfway through
			return;

		Wrong = 0;
		static FLogBudget Budget{ 20 };

		if (Budget.Take())
			LOG_INFO(LogDev, "Victory: corrected the counts: bots {} to {}, players {} to {}, teams {} to {}.", BotsLeft, Bots, PlayersLeft, Players, TeamsLeft, Teams);

		BotsLeft = Bots;
		PlayersLeft = Players;
		TeamsLeft = Teams;
		GameState->OnRep_PlayersLeft();

		if (auto Fn = GameState->FindFunction("OnRep_PlayerBotsLeft"))
			GameState->ProcessEvent(Fn);

		GameState->ForceNetUpdate();
	}

	// Whoever was dead already saw nothing of the end: the storm just stopped (12:51 on 25 December). Send everyone back to the
	// lobby and say who won there.
	inline void SendPlayersBack()
	{
		constexpr const char* Path = "/Script/Engine.PlayerController.ClientReturnToMainMenuWithTextReason";
		auto Text = "The match is over. " + (WinnerName.empty() ? std::string("Nobody") : WinnerName) + " won.";
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		auto Players = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
		int Sent = 0;

		for (int i = 0; i < Players.Num(); ++i)
		{
			SelfTest::Params Return(Path);

			if (Players.at(i) && Return.Set("ReturnReason", UKismetTextLibrary::Conv_StringToText(std::wstring(Text.begin(), Text.end()).c_str())).Call(Players.at(i)))
				++Sent;
		}

		LOG_INFO(LogDev, "Victory: sent {} of {} players back to the lobby: {}", Sent, Players.Num(), Text);
		Players.Free();
	}

	// Called every tick once the bus is done.
	inline void Tick(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, UObject* PhaseLogic, float Time)
	{
		static float NextTime = 0.f, LastTeamSince = -1.f, EndedTime = 0.f;
		static bool bHadOpponents = false, bToldLauncher = false, bSentBack = false;
		static std::vector<FContender> LastTeam;

		if (bEnded)
		{
			// The launcher stops or restarts the server on this exact line, so give everyone time to see the win.
			if (!bSentBack && Time >= EndedTime + 15.f)
			{
				bSentBack = true;
				SendPlayersBack();
			}

			if (!bToldLauncher && Time >= EndedTime + 18.f)
			{
				bToldLauncher = true;
				LOG_INFO(LogDev, "TeamsLeft: 1");
			}

			return;
		}

		if (Time < NextTime)
			return;

		NextTime = Time + 0.5f;

		int Teams = 0;
		auto Contenders = GetContenders(GameMode, Teams);
		CheckCounts(GameState, Contenders, Teams);

		if (Teams > 1)
		{
			bHadOpponents = true;
			LastTeam = Contenders; // Whoever is last if everyone goes at once.
			LastTeamSince = -1.f;
			return;
		}

		// Someone testing alone, without bots, shouldn't win at once.
		if (!bHadOpponents)
			return;

		if (Teams == 1)
			LastTeam = Contenders;
		else if (LastTeam.size() > 1)
			LastTeam.resize(1);

		if (LastTeamSince < 0.f)
			LastTeamSince = Time;

		if (Time - LastTeamSince < 1.f) // A bot whose pawn is being replaced is back by now.
			return;

		std::vector<FContender> Winners;

		for (auto& Contender : LastTeam)
		{
			if (IsLive(Contender.PlayerState, Contender.Index))
				Winners.push_back(Contender);
		}

		EndedTime = Time;
		EndMatch(GameMode, GameState, PhaseLogic, Winners, Time);
	}
}
