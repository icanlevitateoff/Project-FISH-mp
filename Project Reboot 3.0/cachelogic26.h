#pragma once

// 26.30: what happens to a combat cache after it has been placed (drops26.h). Its blueprint has all of it: the loot degrades in steps, using
// it starts a countdown, and then it opens. But in FISH's match of 1 January neither started. All its times are numbers from tables that
// our server doesn't have, so the game takes 1 for each (the same trap as in clamber26.h). So give it real numbers before it starts, and
// where the blueprint still doesn't go on by itself, push it to the next step.
// How long things take is from what FISH and the wiki know: legendary at first, rare after 20 to 37 s, and about 50 s until it opens.
// Log lines start with "Cache:"; -nocachelogic turns it off.

#include "reboot.h"
#include "cacheicon26.h"
#include "fishbots.h"
#include "FortPlayerControllerAthena.h"
#include "net26.h"
#include "selftest.h"
#include <format>
#include <string>
#include <vector>

namespace CacheLogic26
{
	constexpr float DegradeTime = 18.5f, DegradeSteps = 2.f, DegradeWarning = 5.f, Countdown = 50.f;
	constexpr int StateIdle = 2, StateActive = 3; // the blueprint's own order: spawning, idle, active, completed. Idle was seen, active is a guess.

	struct FWatched
	{
		AActor* Actor = nullptr;
		int Index = -1, Serial = 0;
		ULONGLONG Since = 0, DegradeAt = 0, UsedAt = 0, ActiveAt = 0;
		int State = -1, Rarity = -1, Degraded = -1, Ready = -1, UseStep = 0;
		bool bTimer = false, bPushedEnd = false;
		AFortPlayerControllerAthena* User = nullptr; // only used while it's still a live object
		int UserIndex = -1;
		CacheIcon26::FIcon Icon;
	};

	inline std::vector<FWatched> Watched;

	// A number from a table: value, table at +8, names of 4 bytes for the row at +0x10 and the kind of table at +0x14.
	inline std::string SetNumber(AActor* Actor, const char* Name, float Value)
	{
		int Offset = Actor->GetOffset(Name, false);

		if (Offset <= 0)
			return std::format(" {} is missing,", Name);

		auto Number = (uint8*)Actor + Offset;
		auto Text = std::format(" {} {:.1f} (table {}, row {:x}, registry {:x}) -> {:.1f},", Name, *(float*)Number, *(void**)(Number + 8) ? "yes" : "no", *(uint32*)(Number + 0x10), *(uint32*)(Number + 0x14), Value);
		*(float*)Number = Value;
		*(void**)(Number + 8) = nullptr;
		*(uint64*)(Number + 0x10) = 0;
		return Text;
	}

	template <typename T>
	inline T Read(AActor* Actor, const char* Name, T Default)
	{
		int Offset = Actor->GetOffset(Name, false);
		return Offset > 0 ? Actor->Get<T>(Offset) : Default;
	}

	inline bool Call(AActor* Actor, const char* Name)
	{
		auto Function = Actor->FindFunction(Name);

		if (!Function)
		{
			LOG_WARN(LogDev, "Cache: {} has no {}.", Actor->GetName(), Name);
			return false;
		}

		std::vector<uint8> Params(((UStruct*)Function)->GetPropertiesSize() + 32, 0);
		Actor->ProcessEvent(Function, Params.data());
		return true;
	}

	// Right after it was placed, before its blueprint starts the timers.
	inline void Add(AActor* Actor)
	{
		static bool bOff = !RvaOnBuild(26.30, 1) || std::string(GetCommandLineA()).find("-nocachelogic") != std::string::npos;
		auto Item = Actor ? GetItemByIndex(Actor->InternalIndex) : nullptr;

		if (bOff || !Item)
			return;

		std::string Text = SetNumber(Actor, "HF_TimeToDegradeWithLevels", DegradeTime) + SetNumber(Actor, "HF_MaxTimesToDegrade", DegradeSteps) + SetNumber(Actor, "HF_DegradeWarningTime", DegradeWarning)
			+ SetNumber(Actor, "HF_IsDegradingLootEnabled", 1.f) + SetNumber(Actor, "SF_ObjectiveCountdownDuration", Countdown) + SetNumber(Actor, "SF_AllowUnassignedInteraction", 1.f);
		LOG_INFO(LogDev, "Cache: {} gets its numbers:{}", Actor->GetName(), Text);

		FWatched Cache;
		Cache.Actor = Actor;
		Cache.Index = Actor->InternalIndex;
		Cache.Serial = Item->SerialNumber;
		Cache.Since = GetTickCount64();
		Watched.push_back(Cache);
	}

	// A player has used something. The game's own code comes first; Look checks what became of it.
	inline void OnUse(AFortPlayerControllerAthena* Controller, AActor* Actor)
	{
		for (auto& Cache : Watched)
		{
			if (Cache.Actor != Actor || GetObjectByIndex(Cache.Index) != Actor)
				continue;

			LOG_INFO(LogDev, "Cache: {} uses {} (state {}, ready {}, can be used {}).", Controller->GetName(), Actor->GetName(), Cache.State, Cache.Ready, (int)Read<uint8>(Actor, "bCanInteract", 0));

			if (Cache.UsedAt || Cache.ActiveAt)
				return;

			Cache.User = Controller;
			Cache.UserIndex = Controller->InternalIndex;
			Cache.UsedAt = GetTickCount64();
			Cache.UseStep = 0;
		}
	}

	inline void Look(FWatched& Cache)
	{
		auto Actor = Cache.Actor;
		auto Time = GetTickCount64();
		int State = Read<uint8>(Actor, "ECurrentObjectiveState_RepNotify", 0), Rarity = Read<uint8>(Actor, "CurrentDegradedLootRarity", 0);
		int Degraded = Read<int>(Actor, "TimesLootDegradedCount", 0), Ready = Read<uint8>(Actor, "bObjectiveSpawnedAndReady", 0);
		bool bTimer = Read<uint64>(Actor, "TH_ObjectiveTimer", 0) != 0;

		if (State != Cache.State || Rarity != Cache.Rarity || Degraded != Cache.Degraded || Ready != Cache.Ready || bTimer != Cache.bTimer)
		{
			LOG_INFO(LogDev, "Cache: {} after {:.0f} s: state {}, rarity {}, degraded {} times, ready {}, countdown {}.", Actor->GetName(), (Time - Cache.Since) / 1000.0, State, Rarity, Degraded, Ready, bTimer ? "runs" : "off");

			if (Degraded != Cache.Degraded || Ready != Cache.Ready)
				Cache.DegradeAt = Time + (ULONGLONG)(DegradeTime * 1000) + 2000;

			Cache.State = State;
			Cache.Rarity = Rarity;
			Cache.Degraded = Degraded;
			Cache.Ready = Ready;
			Cache.bTimer = bTimer;
			Net26::WakeForReplication(Actor, "combat cache"); // it sleeps between its changes
		}

		if (!Ready)
			return;

		if (State <= StateActive)
			CacheIcon26::Show(Cache.Icon, Actor, Rarity);
		else if (Cache.Icon.bShown)
			CacheIcon26::Hide(Cache.Icon);

		if (State == StateIdle && !Cache.UsedAt && Degraded < (int)DegradeSteps && Time > Cache.DegradeAt)
		{
			Cache.DegradeAt = Time + (ULONGLONG)(DegradeTime * 1000);
			bool bCalled = Call(Actor, "OnDegradeRewardLootRarity");
			LOG_INFO(LogDev, "Cache: {} didn't degrade by itself, {}: rarity {} -> {}.", Actor->GetName(), bCalled ? "so we did it" : "and we can't", Rarity, (int)Read<uint8>(Actor, "CurrentDegradedLootRarity", 0));
		}

		// It was used.
		if (Cache.UsedAt && !Cache.ActiveAt && (bTimer || State > StateIdle))
		{
			Cache.ActiveAt = Time;
			LOG_INFO(LogDev, "Cache: {} is being opened, {} ms after it was used (step {}).", Actor->GetName(), Time - Cache.UsedAt, Cache.UseStep);
		}

		if (Cache.UsedAt && !Cache.ActiveAt && Time - Cache.UsedAt > 500 + Cache.UseStep * 1000ull && Cache.UseStep < 3)
		{
			auto User = GetObjectByIndex(Cache.UserIndex) == Cache.User ? Cache.User : nullptr;
			auto Pawn = User ? (UObject*)User->GetPawn() : nullptr;
			int Step = ++Cache.UseStep;

			if (Step == 1 && Pawn)
			{
				auto Function = Actor->FindFunction("BlueprintOnInteract");
				SelfTest::Params Use(Function ? ((UObject*)Function)->GetPathName() : "");
				bool bCalled = Function && Use.Set<UObject*>("InteractingPawn", Pawn).Call(Actor);
				LOG_INFO(LogDev, "Cache: using {} did nothing, so we tell its blueprint directly: {}.", Actor->GetName(), bCalled);
			}
			else if (Step == 2)
			{
				int Offset = Actor->GetOffset("ECurrentObjectiveState_RepNotify", false), StarterOffset = Actor->GetOffset("PlayerStateThatStartedObjective", false);

				if (Offset > 0)
				{
					if (User && StarterOffset > 0)
						Actor->Get<UObject*>(StarterOffset) = User->GetPlayerState();

					Actor->Get<uint8>(Offset) = StateActive;
					Call(Actor, "OnRep_ECurrentObjectiveState_RepNotify");
				}

				LOG_INFO(LogDev, "Cache: still nothing, so {} goes to state {} by force.", Actor->GetName(), StateActive);
			}
			else if (Step == 3)
			{
				LOG_WARN(LogDev, "Cache: {} can't be started; opening it in {:.0f} s ourselves.", Actor->GetName(), Countdown);
				Cache.ActiveAt = Time;
			}
		}

		// The countdown should have ended.
		if (Cache.ActiveAt && !Cache.bPushedEnd && State <= StateActive && Time - Cache.ActiveAt > (ULONGLONG)(Countdown * 1000) + 3000)
		{
			Cache.bPushedEnd = true;
			bool bCalled = Call(Actor, "ResolveObjectiveTimerEnd");
			LOG_INFO(LogDev, "Cache: {}'s countdown didn't end by itself, so we end it: {}.", Actor->GetName(), bCalled);
		}
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;
		static bool bFailed = false;

		if (Watched.empty() || bFailed || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 250;
		std::erase_if(Watched, [](FWatched& Cache) {
			auto Item = GetItemByIndex(Cache.Index);
			bool bGone = !Item || GetObjectByIndex(Cache.Index) != Cache.Actor || Item->SerialNumber != Cache.Serial || Cache.Actor->IsActorBeingDestroyed();

			if (bGone) // the game drops the icon of an actor that's gone by itself
				LOG_INFO(LogDev, "Cache: one is gone after {} s.", (GetTickCount64() - Cache.Since) / 1000);

			return bGone;
		});

		for (auto& Cache : Watched)
		{
			void* Address = nullptr;

			if (FishBots::RunGuarded([](void* Context) { Look(*(FWatched*)Context); }, &Cache, &Address))
				continue;

			bFailed = true;
			LOG_ERROR(LogDev, "Cache: caught a crash at exe+0x{:x}, so the caches are on their own now.", __int64(Address) - __int64(GetModuleHandleW(0)));
			return;
		}
	}
}
