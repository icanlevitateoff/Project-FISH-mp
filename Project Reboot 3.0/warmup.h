#pragma once

// Sets the warmup countdown on any build.
// Up to ~25.x the countdown lives on the GameState. In 26.x it moved to the
// GameState's GamePhaseLogic component, found with GetComponentByClass (FortGameStateComponent_BattleRoyaleGamePhaseLogic).
// Writing through a missing offset (-1) corrupts the object's vtable, so every write is guarded.

#include "FortGameStateAthena.h"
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

		if (auto Component = ((AFortGameStateAthena*)GameState)->GetGamePhaseLogic())
		{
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

		// Durations live on the GameMode up to ~25.x and on the GamePhaseLogic component in 26.x.
		auto SetDuration = [&](const char* Name, float Value)
		{
			if (Value < 0)
				return;

			int Offset = GameMode ? GameMode->GetOffset(Name, false) : -1;

			if (Offset != -1)
			{
				GameMode->Get<float>(Offset) = Value;
				return;
			}

			if (Owner && Owner != GameState)
			{
				Offset = Owner->GetOffset(Name, false);

				if (Offset != -1)
					Owner->Get<float>(Offset) = Value;
			}
		};

		SetDuration("WarmupCountdownDuration", Duration);
		SetDuration("WarmupEarlyCountdownDuration", EarlyDuration);
	}
}
