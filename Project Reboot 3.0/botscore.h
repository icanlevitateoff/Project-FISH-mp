#pragma once

// Measures the bots in a test match (-fishtest) against FISH's targets for a finished version (the wiki's "Version support" page):
//
//   - Stuck: a minute without real progress is 1 point, dying while still there is 1 more. Under 0.5 points per 100 bots.
//   - Accuracy: at least 90% like it should be. The brain knows how often each shot should have hit (skill and distance).
//
// Neither ever ends a test early: they are only judged once the match is over, to get the full picture (FISH).
// One match has too few bots for the first, so the last seven count together. The second only looks further back when a match had few shots,
// as the aim gets corrected from match to match: %TEMP%\FishMP\botscore-<version>.txt, delete it to start over.

#include "build_info.h"
#include "fishbots.h"
#include "FortWeapon.h"
#include "testmode.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace BotScore
{
	constexpr float StuckAfter = 60.f;       // the game's seconds
	constexpr double ProgressAway = 1000.0;  // 10 m from where it was
	constexpr float SmallCircle = 3000.f;    // From here on there's nowhere left to go.
	constexpr size_t KeepMatches = 7;
	constexpr int EnoughBots = 600;          // With 0 of 600 stuck, more than 0.5% is unlikely.
	constexpr double MaxPoints = 0.5;        // per 100 bots
	constexpr double EnoughHits = 100.0;

	struct FBot
	{
		int Index = -1;
		FVector Anchor, Last;
		float Since = 0.f, SeenAt = 0.f, Health = 0.f;
		AActor* Weapon = nullptr; // Only compared.
		int Ammo = 0;
		bool bStuckNow = false, bCounted = false, bGone = false;
	};

	struct FMatch { std::string Commit; int Bots = 0, Stuck = 0, Died = 0, Shots = 0, Hits = 0; double Wanted = 0.0; };

	struct FResult { bool bEnough = false, bGood = false, bHopeless = false; std::string Detail; };

	inline std::map<AActor*, FBot> Bots; // by controller
	inline FMatch This;

	// What one of our own bots is doing, for the log.
	inline std::string Describe(AActor* Controller)
	{
		if (TestMode::DescribeBot)
			return TestMode::DescribeBot(Controller);

		for (auto B : FishBots::AllBots)
		{
			if ((AActor*)B->Controller != Controller || !B->Pawn)
				continue;

			return std::format(" ({}, {} driving, movement {}, {}, {:.0f} s after landing{}{})", FishBots::StateName(B->State), B->bNative && !B->bTreePaused ? "the game" : "our brain",
				(int)FishBots::Native::GetMovementMode(B->Pawn), B->bHasMoveTarget ? std::format("goal {:.0f} m away", FishBots::Dist2D(B->MoveTarget, B->Pawn->GetActorLocation()) / 100) : std::string("no goal"),
				FishBots::Now() - B->LandedTime, B->bHasWeapon ? ", armed" : ", unarmed", FishBots::Stuck::IsWorldLoaded(B) ? "" : ", map not loaded there");
		}

		return "";
	}

	inline void CountStuck(FBot& Bot, const char* Why, AActor* Controller)
	{
		if (Bot.bCounted) // Once per bot.
			return;

		Bot.bCounted = true;
		++This.Stuck;
		LOG_INFO(LogDev, "[Test] stuck bot {} ({}): {} at {:.0f} {:.0f} {:.0f}{}.", This.Stuck, Controller->GetName(), Why, (double)Bot.Anchor.X, (double)Bot.Anchor.Y, (double)Bot.Anchor.Z,
			Describe(Controller));
	}

	// A living bot, once a second. Time is the game's.
	inline void LookAt(AActor* Controller, AFortPawn* Pawn, float Time, float StormRadius)
	{
		auto& Bot = Bots[Controller];
		auto Place = Pawn->GetActorLocation();
		auto Weapon = Pawn->GetCurrentWeapon();
		int Ammo = Weapon ? Weapon->GetAmmoCount() : 0;
		float Health = Pawn->GetHealth();
		bool bNew = Bot.Index != Controller->InternalIndex;

		if (bNew) // Also another one at the same address.
		{
			Bot = FBot{ Controller->InternalIndex };
			++This.Bots;
		}

		bool bMovedByUs = false;

		// Our rescue puts bots that don't get on somewhere else, sometimes before the minute is over. That isn't progress.
		for (int i = (int)FishBots::Stuck::Rescued.size() - 1; i >= 0; --i)
		{
			if (FishBots::Stuck::Rescued[i] != Controller->InternalIndex)
				continue;

			FishBots::Stuck::Rescued.erase(FishBots::Stuck::Rescued.begin() + i);
			CountStuck(Bot, "had to be moved elsewhere", Controller);
			bMovedByUs = true;
		}

		// Getting away, shooting or healing.
		bool bProgress = bNew || bMovedByUs || FishBots::Dist3D(Bot.Anchor, Place) > ProgressAway || (Weapon == Bot.Weapon && Ammo < Bot.Ammo) || Health > Bot.Health + 0.5f
			|| (StormRadius > 0.f && StormRadius < SmallCircle);

		Bot.Weapon = Weapon;
		Bot.Ammo = Ammo;
		Bot.Health = Health;
		Bot.Last = Place;
		Bot.SeenAt = Time;

		if (bProgress)
		{
			Bot.Anchor = Place;
			Bot.Since = Time;
			Bot.bStuckNow = false;
		}
		else if (Time - Bot.Since >= StuckAfter && !Bot.bStuckNow)
		{
			Bot.bStuckNow = true;
			CountStuck(Bot, "a minute without progress", Controller);
		}
	}

	// After all living bots were looked at.
	inline void LookForDead(float Time, int Alive)
	{
		int Missing = 0;

		for (auto& [Controller, Bot] : Bots)
			Missing += !Bot.bGone && Bot.SeenAt < Time;

		bool bAllGone = Alive == 0 && Missing > 5; // The match was cleared away, nobody died.

		for (auto& [Controller, Bot] : Bots)
		{
			if (Bot.bGone || Bot.SeenAt >= Time)
				continue;

			Bot.bGone = true;

			if (!Bot.bStuckNow || bAllGone)
				continue;

			++This.Died;
			LOG_INFO(LogDev, "[Test] a stuck bot died at {:.0f} {:.0f} {:.0f}{}.", (double)Bot.Last.X, (double)Bot.Last.Y, (double)Bot.Last.Z, FishBots::IsInStorm(Bot.Last) ? " in the storm" : "");
		}
	}

	inline void CountShots()
	{
		This.Shots = This.Hits = 0;
		This.Wanted = 0.0;

		for (auto& Aim : FishBots::TierAim)
		{
			This.Shots += Aim.MatchShots;
			This.Hits += Aim.MatchHits;
			This.Wanted += Aim.MatchWanted;
		}
	}

	inline std::wstring GetPath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		return std::wstring(Temp) + L"FishMP\\botscore-" + std::format(L"{:.2f}", Fortnite_Version) + L".txt";
	}

	// The matches before this one, oldest first.
	inline std::vector<FMatch> ReadEarlier()
	{
		std::vector<FMatch> Matches;
		std::ifstream File(GetPath().c_str());
		std::string Line;

		while (std::getline(File, Line))
		{
			std::istringstream Words(Line);
			FMatch Match;

			if (Words >> Match.Commit >> Match.Bots >> Match.Stuck >> Match.Died >> Match.Shots >> Match.Wanted >> Match.Hits && Match.Bots > 0)
				Matches.push_back(Match);
		}

		if (Matches.size() > KeepMatches - 1)
			Matches.erase(Matches.begin(), Matches.end() - (KeepMatches - 1));

		return Matches;
	}

	inline FResult RateStuck(const std::vector<FMatch>& Matches)
	{
		int Total = 0, Points = 0;

		for (auto& Match : Matches)
		{
			Total += Match.Bots;
			Points += Match.Stuck + Match.Died;
		}

		FResult Result;
		double Score = Total ? Points * 100.0 / Total : 0.0;
		Result.bEnough = Total >= EnoughBots;
		Result.bGood = Score < MaxPoints;
		Result.bHopeless = Points * 100.0 / EnoughBots >= MaxPoints; // Can't get under it any more with this many.
		Result.Detail = std::format("{} stuck and {} died of it in this match, {:.2f} points per 100 bots over {} matches with {} bots (under {:.1f} wanted)", This.Stuck, This.Died, Score,
			Matches.size(), Total, MaxPoints);
		return Result;
	}

	inline FResult RateAccuracy(const std::vector<FMatch>& Matches)
	{
		int Shots = 0, Hits = 0, Counted = 0;
		double Wanted = 0.0;

		for (size_t i = Matches.size(); i > 0 && Wanted < EnoughHits; --i) // the newest first
		{
			Shots += Matches[i - 1].Shots;
			Hits += Matches[i - 1].Hits;
			Wanted += Matches[i - 1].Wanted;
			++Counted;
		}

		FResult Result;
		double Share = Wanted > 0.0 ? Hits / Wanted : 0.0;
		Result.bEnough = Wanted >= EnoughHits;
		Result.bGood = Result.bEnough && std::abs(Share - 1.0) <= 0.1 + 2.0 / std::sqrt(Wanted); // 10% off, and room for luck that shrinks with more shots
		Result.Detail = std::format("{} of {} shots hit ({:.1f}%, {:.1f}% wanted at those distances) over {} match(es)", Hits, Shots, Shots ? Hits * 100.0 / Shots : 0.0, Shots ? Wanted * 100.0 / Shots : 0.0,
			Counted);
		return Result;
	}

	// Once, at the end of the match.
	inline std::vector<FMatch> Save()
	{
		auto Matches = ReadEarlier();
		This.Commit = std::string(FISHMP_COMMIT).empty() ? "local" : FISHMP_COMMIT;
		CountShots();
		Matches.push_back(This);

		std::ofstream File(GetPath().c_str(), std::ios::trunc | std::ios::binary);

		for (auto& Match : Matches)
			File << std::format("{} {} {} {} {} {:.2f} {}\n", Match.Commit, Match.Bots, Match.Stuck, Match.Died, Match.Shots, Match.Wanted, Match.Hits);

		return Matches;
	}
}
