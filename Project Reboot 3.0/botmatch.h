#pragma once

// -fishtest: the server plays a match with bots only and writes down what worked, so that a build can be checked without anyone
// playing it. The launcher's --test starts it. Results go to %TEMP%\FishMP\test-<version>.json, written again every few seconds:
// if the server crashes, "finished" stays false and the checks it never reached say "wait". At the end the server closes itself.
//
// Nothing here changes how bots or loot behave, but what waits for a player to come near (cars, animals) also comes for three of the bots. The clock runs faster once the bus flies (-fishtestspeed=1 for the normal speed).

#include "testmode.h"
#include "botscore.h"
#include "spawncheck.h"
#include "build_info.h"
#include "fishbots.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "FortWeapon.h"
#include "GameplayStatics.h"
#include "globals.h"
#include "nav11.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <string>
#include <vector>

void SetUpMatchWithoutPlayers(); // FortGameModeAthena.cpp: what the first player's arrival usually sets off.

namespace BotMatch
{
	enum EState { Wait, Pass, Fail, Skip };

	struct FCheck
	{
		const char* Name;
		int State = Wait;
		std::string Detail;
	};

	struct FSeen
	{
		int Index = -1;
		FVector LobbyFrom, LandedAt;
		bool bLobbyMoved = false, bLanded = false, bMoved = false, bArmed = false, bInLobby = false;
	};

	inline std::vector<FCheck> Checks = { { "loaded" }, { "lobby" }, { "floor_loot" }, { "bots_spawn" }, { "bots_walk_in_lobby" }, { "bus" }, { "bots_land" },
		{ "bots_walk_after_landing" }, { "chests" }, { "bots_find_guns" }, { "bots_hit_each_other" }, { "bots_accuracy" }, { "bots_stuck" }, { "storm" }, { "match_ends" }, { "server_speed" },
		{ "vehicles" }, { "vending_machines" }, { "upgrade_benches" }, { "reboot_vans" }, { "supply_drops" }, { "combat_caches" }, { "llamas" }, { "foraged_items" }, { "characters" },
		{ "animals" }, { "campfires" }, { "ziplines" }, { "gas_pumps" }, { "bounty_boards" }, { "holo_chests" }, { "special_chests" }, { "rare_chests" }, { "rare_ammo_boxes" } };

	inline std::map<AActor*, FSeen> Seen; // by controller
	inline ULONGLONG StartedAt = 0, OpenAt = 0, LobbyAt = 0, BusAt = 0, NextLook = 0, NextWrite = 0, FewSince = 0;
	inline int Ticks = 0, Hits = 0, Full = 0, Empty = 0, MostBots = 0, Alive = 0;
	inline float FirstRadius = 0.f, LastRadius = 0.f;
	inline float BusClock = 0.f; // The game's clock when the bus started.
	inline bool bSetUp = false, bFinished = false;
	inline std::string Now = "loading the game"; // what is happening, for whoever watches the test

	inline std::wstring GetPath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		return Folder + L"\\test-" + std::format(L"{:.2f}", Fortnite_Version) + L".json";
	}

	inline void Write()
	{
		static const char* Names[] = { "wait", "pass", "fail", "skip" };
		std::string Text = std::format("{{\"format\":1,\"version\":\"{:.2f}\",\"commit\":\"{}\",\"finished\":{},\"seconds\":{},\"now\":\"{}\",\"checks\":[", Fortnite_Version, FISHMP_COMMIT,
			bFinished ? "true" : "false", StartedAt ? (GetTickCount64() - StartedAt) / 1000 : 0, Now);

		for (size_t i = 0; i < Checks.size(); ++i) // The details are our own words, without quotes or backslashes.
			Text += std::format("{}{{\"name\":\"{}\",\"state\":\"{}\",\"detail\":\"{}\"}}", i ? "," : "", Checks[i].Name, Names[Checks[i].State], Checks[i].Detail);

		// Through a second file, so that nobody reads half of it.
		auto Path = GetPath(), Part = Path + L".part";
		{
			std::ofstream File(Part.c_str(), std::ios::trunc | std::ios::binary);
			File << Text << "]}\n";
		}
		MoveFileExW(Part.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING);
	}

	inline void Set(const char* Name, int State, const std::string& Detail)
	{
		static const char* Names[] = { "WAIT", "PASS", "FAIL", "SKIP" };

		for (auto& Check : Checks)
		{
			if (std::string(Check.Name) != Name)
				continue;

			bool bChanged = Check.State != State;
			Check.State = State;
			Check.Detail = Detail;

			if (bChanged)
			{
				LOG_INFO(LogDev, "[Test] {} {}: {}", Names[State], Name, Detail);
				Write();
			}
		}
	}

	inline int GetState(const char* Name)
	{
		for (auto& Check : Checks)
		{
			if (std::string(Check.Name) == Name)
				return Check.State;
		}

		return Skip;
	}

	// As soon as the version is known: from then on a crash leaves a file behind.
	inline void Begin()
	{
		if (!TestMode::IsOn())
			return;

		StartedAt = GetTickCount64();
		Write();
		LOG_INFO(LogDev, "[Test] a match without players, the results go to %TEMP%/FishMP/test-{:.2f}.json.", Fortnite_Version);
	}

	inline void OnContainer(int Drops)
	{
		if (TestMode::IsOn())
			++(Drops > 0 ? Full : Empty);
	}

	inline void OnHit(AActor* Shooter, AActor* Victim)
	{
		if (TestMode::IsOn() && Victim && Shooter != Victim)
			++Hits;
	}

	// An own number behind a flag like "-fishtestspeed=".
	inline float ReadNumber(const char* Flag, float Usual)
	{
		std::string Line = GetCommandLineA();
		auto At = Line.find(Flag);
		return At == std::string::npos ? Usual : (float)std::atof(Line.c_str() + At + strlen(Flag));
	}

	inline void SetSpeed(float Speed)
	{
		static FishBots::FnCall Call("/Script/Engine.GameplayStatics.SetGlobalTimeDilation");
		static auto Statics = FindObject<UObject>(L"/Script/Engine.Default__GameplayStatics");

		if (!Statics || !Call.IsValid())
			return;

		Call.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("TimeDilation", Speed).Call(Statics);
		static FLogBudget Budget{ 40 };

		if (Budget.Take())
			LOG_INFO(LogDev, "[Test] the clock runs {:.2f} times as fast now.", Speed);
	}

	// At twice the speed and 30 updates a second, everything moved in steps twice as long as in a real match (FISH asked, 31 December).
	// So the server updates more often as well, and if it can't keep up, the clock slows down instead: always 30 updates per second of the game.
	inline void KeepSteps(ULONGLONG Time, float Wanted)
	{
		static ULONGLONG Since = 0;
		static int Before = 0;
		static float Current = 0.f;

		if (Wanted == 1.f)
			return;

		if (!Since)
		{
			MaxTickRate = 30.f * (std::max)(1.f, Wanted);
			SetSpeed(Current = Wanted);
		}
		else if (Time - Since < 2000)
			return;
		else
		{
			float New = std::clamp((Ticks - Before) * 1000.f / (Time - Since) / 30.f, 0.5f, Wanted);

			if (New > Wanted * 0.95f)
				New = Wanted;

			if (std::abs(New - Current) > 0.05f)
				SetSpeed(Current = New);
		}

		Since = Time;
		Before = Ticks;
	}

	// Too little to judge yet counts neither for nor against the version.
	inline void RateBots()
	{
		static bool bDone = false;
		int Landed = GetState("bots_land"), OnTheirFeet = GetState("bots_walk_after_landing");

		if (bDone || Landed != Pass || OnTheirFeet == Skip) // Without a real match the numbers mean nothing.
		{
			if (!bDone)
			{
				for (auto Name : { "bots_accuracy", "bots_stuck" })
					Set(Name, Skip, "only counts when most bots land and can walk");
			}

			return;
		}

		bDone = true;
		auto Matches = BotScore::Save();
		auto Stuck = BotScore::RateStuck(Matches), Aim = BotScore::RateAccuracy(Matches);

		Set("bots_stuck", Stuck.bHopeless || (Stuck.bEnough && !Stuck.bGood) ? Fail : Stuck.bEnough ? Pass : Skip, Stuck.Detail + (Stuck.bEnough || Stuck.bHopeless ? "" : ", not enough matches yet"));

		if (HasServerFixes() || UsesGameBots())
			Set("bots_accuracy", !Aim.bEnough ? Skip : Aim.bGood ? Pass : Fail, Aim.Detail + (Aim.bEnough ? "" : ", not enough shots yet"));
		else
			Set("bots_accuracy", Skip, "hits aren't seen on this version");
	}

	inline void RateSpawns(bool bEnd)
	{
		SpawnCheck::Look();

		for (auto& Result : SpawnCheck::Judge(bEnd, Fortnite_Version < 20 || GetState("bots_land") == Pass))
		{
			if (GetState(Result.Name) != Pass || Result.State == Pass)
				Set(Result.Name, Result.State, Result.Detail);
		}
	}

	inline void Finish()
	{
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { RateSpawns(true); }, nullptr, &Address))
			LOG_ERROR(LogDev, "[Test] couldn't rate what is on the map, crash at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));

		if (!FishBots::RunGuarded([](void*) { RateBots(); }, nullptr, &Address))
			LOG_ERROR(LogDev, "[Test] couldn't rate the bots, crash at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));

		bFinished = true;
		int Failed = 0;

		for (auto& Check : Checks)
		{
			if (Check.State == Wait)
			{
				Check.State = Fail;
				Check.Detail = "never happened" + (Check.Detail.empty() ? std::string() : " (" + Check.Detail + ")");
				LOG_INFO(LogDev, "[Test] FAIL {}: {}", Check.Name, Check.Detail);
			}

			Failed += Check.State == Fail;
		}

		Write();
		LOG_INFO(LogDev, "[Test] finished, {} of {} checks failed. Closing the server.", Failed, Checks.size());
		Sleep(500); // for the log
		TerminateProcess(GetCurrentProcess(), Failed ? 10 : 0);
	}

	// Every bot with a player state: henchmen and bosses have none, and don't count as players.
	inline std::vector<std::pair<AActor*, AFortPawn*>> GetBots()
	{
		std::vector<std::pair<AActor*, AFortPawn*>> Bots;

		if (!FishBots::AllBots.empty())
		{
			for (auto Bot : FishBots::AllBots)
			{
				if (Bot->IsAlive() && Bot->Controller)
					Bots.push_back({ (AActor*)Bot->Controller, (AFortPawn*)Bot->Pawn });
			}

			return Bots;
		}

		for (auto Actor : Nav11::FindActors(L"/Script/FortniteGame.FortAthenaAIBotController"))
		{
			auto Controller = (AController*)Actor;

			if (Controller && !Controller->IsActorBeingDestroyed() && Controller->GetPlayerState() && !Nav11::IsGuard(Controller))
				Bots.push_back({ Actor, Cast<AFortPawn>(Controller->GetPawn()) });
		}

		return Bots;
	}

	inline bool HoldsGun(AFortPawn* Pawn)
	{
		static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
		auto Weapon = Pawn->GetCurrentWeapon();
		auto Data = Weapon ? Weapon->GetWeaponData() : nullptr;
		return Data && RangedClass && Data->IsA(RangedClass);
	}

	// On 22.40 to 25.30 our bots copy their walking speed from a player (FishBots::GiveSpeeds). Without one they can't take a step.
	inline bool LacksSpeed(AFortPawn* Pawn)
	{
		static int SetOffset = Pawn->GetOffset("MovementSet", false);
		auto Set = SetOffset != -1 ? Pawn->Get<UObject*>(SetOffset) : nullptr;
		int Offset = Set ? Set->GetOffset("RunSpeed", false) : -1;
		return Offset != -1 && *(float*)(__int64(Set) + Offset + 12) <= 0.f; // a function table, the base value, the current value
	}

	inline float GetStormRadius()
	{
		auto Indicator = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetSafeZoneIndicator();
		static int Offset = Indicator ? Indicator->GetOffset("Radius", false) : -1;

		if (!Indicator)
			return 0.f;

		if (Offset == -1)
			Offset = Indicator->GetOffset("Radius", false);

		return Offset == -1 ? 0.f : Indicator->Get<float>(Offset);
	}

	inline void LookAtLoot()
	{
		auto Pickups = Nav11::FindActors(L"/Script/FortniteGame.FortPickupAthena");
		int Below = 0;

		for (auto Pickup : Pickups)
			Below += Pickup && Pickup->GetActorLocation().Z < -10000;

		int Good = (int)Pickups.size() - Below;
		Set("floor_loot", Good >= 200 ? Pass : Wait, std::format("{} pickups, {} of them far below the map", Pickups.size(), Below));
	}

	inline void LookAtBots(bool bInMatch, float SinceBus)
	{
		int InLobby = 0, LobbyMoved = 0, Landed = 0, Moved = 0, Armed = 0;
		Alive = 0;
		int Bodies = 0, Slow = 0;
		std::vector<FVector> Places;

		for (auto& [Controller, Pawn] : GetBots())
		{
			bool bBody = Pawn && !Pawn->IsActorBeingDestroyed();

			if (bBody || SinceBus < 120.f) // Bots on the bus have no body on some builds.
				++Alive;

			auto& Bot = Seen[Controller];

			if (Bot.Index != Controller->InternalIndex) // another one at the same address
				Bot = FSeen{ Controller->InternalIndex };

			if (!bBody)
				continue;

			++Bodies;
			Slow += LacksSpeed(Pawn);
			auto Place = Pawn->GetActorLocation();
			bool bWalking = FishBots::Native::GetMovementMode(Pawn) == 1;

			if (!bInMatch)
			{
				if (!Bot.bInLobby && bWalking)
				{
					Bot.bInLobby = true;
					Bot.LobbyFrom = Place;
				}
				else if (Bot.bInLobby && FishBots::Dist2D(Bot.LobbyFrom, Place) > 500)
					Bot.bLobbyMoved = true;

				continue;
			}

			if (SinceBus > 5.f && Pawn->GetHealth() > 0.f)
				BotScore::LookAt(Controller, Pawn, SinceBus, LastRadius);

			// On the ground and away from the lobby.
			if (!Bot.bLanded && bWalking && SinceBus > 5.f && (!Bot.bInLobby || FishBots::Dist2D(Bot.LobbyFrom, Place) > 10000))
			{
				Bot.bLanded = true;
				Bot.LandedAt = Place;
			}
			else if (Bot.bLanded && FishBots::Dist2D(Bot.LandedAt, Place) > 1500)
				Bot.bMoved = true;

			Bot.bArmed |= Bot.bLanded && HoldsGun(Pawn);

			if (Bot.bLanded && Places.size() < 3)
				Places.push_back(Place);
		}

		TestMode::Places = Places;

		if (bInMatch)
			BotScore::LookForDead(SinceBus, Alive);

		MostBots = (std::max)(MostBots, Alive);

		for (auto& [Controller, Bot] : Seen)
		{
			InLobby += Bot.bInLobby;
			LobbyMoved += Bot.bLobbyMoved;
			Landed += Bot.bLanded;
			Moved += Bot.bMoved;
			Armed += Bot.bArmed;
		}

		static bool bNoSpeed = false;
		bNoSpeed |= Bodies >= 10 && Slow == Bodies;
		int Wanted = (std::max)(1, FishBots::MaxBots);
		Set("bots_spawn", MostBots * 10 >= Wanted * 8 ? Pass : Wait, std::format("{} of {} bots", MostBots, Wanted));

		if (!bNoSpeed)
			Set("bots_walk_in_lobby", InLobby >= 10 && LobbyMoved * 10 >= InLobby * 3 ? Pass : Wait, std::format("{} of {} bots walked 5 m", LobbyMoved, InLobby));

		if (bNoSpeed)
		{
			for (auto Name : { "bots_walk_in_lobby", "bots_walk_after_landing", "chests", "bots_find_guns", "bots_hit_each_other" })
				Set(Name, Skip, "bots only get their walking speed from a player on this version");
		}

		if (!bInMatch)
			return;

		Set("bots_land", MostBots >= 10 && Landed * 10 >= MostBots * 7 ? Pass : Wait, std::format("{} of {} bots stood on the ground", Landed, MostBots));

		if (bNoSpeed)
			return;

		Set("bots_walk_after_landing", Landed >= 10 && Moved * 2 >= Landed ? Pass : Wait, std::format("{} of {} bots got 15 m away from where they landed", Moved, Landed));
		Set("bots_find_guns", Landed >= 10 && Armed * 10 >= Landed * 3 ? Pass : Wait, std::format("{} of {} bots held a gun", Armed, Landed));
		Set("chests", Full >= 10 && Full >= Empty * 4 ? Pass : Wait, std::format("{} containers gave loot, {} were empty", Full, Empty));

		if (HasServerFixes() || UsesGameBots()) // Hits are only seen there.
			Set("bots_hit_each_other", Hits >= 20 ? Pass : Wait, std::format("{} hits", Hits));
		else
			Set("bots_hit_each_other", Skip, "hits aren't seen on this version");
	}

	// One line on what the match is doing, in the results file with every write and in the log twice a minute.
	inline void Say(const std::string& Text)
	{
		static ULONGLONG NextLog = 0;
		Now = Text;

		if (GetTickCount64() < NextLog)
			return;

		NextLog = GetTickCount64() + 30000;
		LOG_INFO(LogDev, "[Test] now: {}.", Now);
	}

	inline void Look()
	{
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		static const float Speed = std::clamp(ReadNumber("-fishtestspeed=", 2.f), 0.5f, 8.f);

		if (!GameState)
			return;

		if (!OpenAt)
		{
			OpenAt = Time;
			Set("loaded", Pass, std::format("after {} s", (Time - StartedAt) / 1000));
		}

		auto Phase = GameState->GetGamePhase();

		if (!LobbyAt)
		{
			if (Phase == EAthenaGamePhase::Warmup)
			{
				LobbyAt = Time;
				Set("lobby", Pass, std::format("{} s after loading", (Time - OpenAt) / 1000));
			}
			else if (Time - OpenAt > 180000)
			{
				Set("lobby", Fail, std::format("still in phase {} after 3 minutes", (int)Phase));
				Finish();
			}

			Say(LobbyAt ? "the lobby opened" : std::format("waiting for the lobby, {} s", (Time - OpenAt) / 1000));
			return;
		}

		if (!bSetUp)
		{
			bSetUp = true;

			SetUpMatchWithoutPlayers();
		}

		bool bInMatch = Phase > EAthenaGamePhase::Warmup || FishBots::OverrideAircraft;

		if (bInMatch && !BusAt)
		{
			BusAt = Time;
			Ticks = 0;
			Set("bus", Pass, std::format("{} s after the lobby opened", (Time - LobbyAt) / 1000));
			BusClock = FishBots::Now();
		}

		if (BusAt)
			KeepSteps(Time, Speed);

		float SinceBus = BusAt ? FishBots::Now() - BusClock : 0.f; // in the game's seconds

		if (GetState("floor_loot") == Wait && Time - LobbyAt > 15000)
			LookAtLoot();

		if (!bInMatch && !FishBots::Drop::IsDone()) // Waiting for the map stops the whole server, bots too.
			SpawnCheck::LoadMap();

		LookAtBots(bInMatch, SinceBus);

		if (Time - LobbyAt > 3000)
			RateSpawns(false);

		if (!bInMatch)
		{
			Say(std::format("lobby, {} of {} bots, bus not here yet, {} s", Alive, FishBots::MaxBots, (Time - LobbyAt) / 1000));

			if (Time - LobbyAt > 300000)
			{
				Set("bus", Fail, "didn't start within 5 minutes");
				Finish();
			}

			return;
		}

		if (float Radius = GetStormRadius(); Radius > 0.f)
		{
			FirstRadius = (std::max)(FirstRadius, Radius);
			LastRadius = Radius;
			Set("storm", LastRadius < FirstRadius * 0.8f ? Pass : GetState("storm"), std::format("the circle went from {:.0f} to {:.0f} m", FirstRadius / 100.f, LastRadius / 100.f));
		}

		Say(std::format("{} bots alive{}, {}:{:02} after the bus", Alive, // the launcher shows about 45 characters
			LastRadius > 0.f ? std::format(", storm {:.0f} m", LastRadius / 100.f) : std::string(), (int)SinceBus / 60, (int)SinceBus % 60));

		if (SinceBus > 30.f)
		{
			float PerSecond = Ticks * 1000.f / (Time - BusAt);
			Set("server_speed", PerSecond >= 18.f ? Pass : Fail, std::format("{:.0f} updates per second on average{}", PerSecond, MaxTickRate > 31.f ? std::format(", {:.0f} wanted for this speed", MaxTickRate) : std::string()));
		}

		// One left, or nobody.
		// If they never landed, that's no end of a match: go on for 15 minutes of the game, so that the storm and the rest are still seen.
		bool bPlayed = GetState("bots_land") == Pass;

		if (Alive > 1 || SinceBus < (bPlayed ? 150.f : 900.f))
			FewSince = 0;
		else if (!FewSince)
			FewSince = Time;
		else if (Time - FewSince > 5000)
		{
			if (!bPlayed)
				Set("match_ends", Fail, std::format("{} bots left, but most never landed", Alive));
			else if (MostBots >= 10)
				Set("match_ends", Pass, std::format("{} bots left after {:.0f} minutes of the game", Alive, SinceBus / 60.f));

			Finish();
		}

		if (SinceBus > 1800.f)
		{
			Set("match_ends", Fail, std::format("{} bots still alive after 30 minutes of the game", Alive));
			Finish();
		}
	}

	// Called by the server every tick.
	inline void Tick()
	{
		if (!TestMode::IsOn() || bFinished || !Globals::bStartedListening)
			return;

		auto Time = GetTickCount64();
		++Ticks;

		if (Time >= NextWrite)
		{
			NextWrite = Time + 5000;
			Write();
		}

		if (Time < NextLook)
			return;

		NextLook = Time + 1000;
		void* Address = nullptr;
		static int Crashes = 0;

		if (!FishBots::RunGuarded([](void*) { Look(); }, nullptr, &Address))
		{
			LOG_ERROR(LogDev, "[Test] caught a crash in the test itself at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));

			if (++Crashes >= 20)
				Finish();
		}
	}
}
