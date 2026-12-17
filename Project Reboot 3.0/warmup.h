#pragma once

// Sets the warmup countdown on any build.
// Up to ~25.x the countdown lives on the GameState. In 26.x it moved to the
// GameState's GamePhaseLogic component (FortGameStateComponent_BattleRoyaleGamePhaseLogic).
// Writing through a missing offset (-1) corrupts the object's vtable, so every write is guarded.

#include "Object.h"
#include "log.h"

namespace Warmup
{
	// The object that holds WarmupCountdownStartTime/EndTime, or nullptr if none was found.
	inline UObject* GetCountdownOwner(UObject* GameState, int& OutStartOffset, int& OutEndOffset)
	{
		OutStartOffset = OutEndOffset = -1;

		if (!GameState)
			return nullptr;

		int End = GameState->GetOffset("WarmupCountdownEndTime", false);
		int Start = GameState->GetOffset("WarmupCountdownStartTime", false);

		if (End != -1)
		{
			OutStartOffset = Start;
			OutEndOffset = End;
			return GameState;
		}

		for (const char* PropName : { "GamePhaseLogic", "CachedGamePhaseLogic" })
		{
			int CompOffset = GameState->GetOffset(PropName, false);

			if (CompOffset == -1)
				continue;

			auto Component = GameState->Get<UObject*>(CompOffset);

			if (!Component)
				continue;

			End = Component->GetOffset("WarmupCountdownEndTime", false);
			Start = Component->GetOffset("WarmupCountdownStartTime", false);

			if (End != -1)
			{
				OutStartOffset = Start;
				OutEndOffset = End;
				return Component;
			}
		}

		return nullptr;
	}

	// Pass a negative Duration/EarlyDuration to leave that GameMode field alone.
	inline void Set(UObject* GameMode, UObject* GameState, float StartTime, float EndTime, float Duration, float EarlyDuration, bool bSetStart = true)
	{
		int StartOffset, EndOffset;
		auto Owner = GetCountdownOwner(GameState, StartOffset, EndOffset);

		if (Owner)
		{
			Owner->Get<float>(EndOffset) = EndTime;

			if (bSetStart && StartOffset != -1)
				Owner->Get<float>(StartOffset) = StartTime;
		}
		else
		{
			static bool bWarned = false;

			if (!bWarned)
			{
				bWarned = true;
				LOG_WARN(LogDev, "Warmup: no WarmupCountdownEndTime on GameState or its GamePhaseLogic; countdown not set.");
			}
		}

		if (GameMode)
		{
			int DurationOffset = GameMode->GetOffset("WarmupCountdownDuration", false);
			int EarlyDurationOffset = GameMode->GetOffset("WarmupEarlyCountdownDuration", false);

			if (Duration >= 0 && DurationOffset != -1)
				GameMode->Get<float>(DurationOffset) = Duration;

			if (EarlyDuration >= 0 && EarlyDurationOffset != -1)
				GameMode->Get<float>(EarlyDurationOffset) = EarlyDuration;
		}
	}
}
