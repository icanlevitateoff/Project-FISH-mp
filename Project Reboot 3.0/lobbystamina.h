#pragma once

// 20.00 and up: in the lobby nobody has stamina for tactical sprint on most versions (FISH, 31 December). The character there never gets its
// maximum or its refill, which arrive with the one from the bus. Fill them in until the bus leaves. The server does it for everybody.
// The player's game does it for itself too, because it decides first whether a sprint may start, and numbers written straight into the
// server's memory may not be sent. Used by both. Log lines start with "Lobby stamina"; -nolobbystamina turns it off.

#include "reboot.h"
#include "log.h"
#include "selftest.h"
#include "sprintenergy.h"
#include <algorithm>
#include <format>
#include <map>
#include <string>

namespace LobbyStamina
{
	constexpr float Refill = 6.25f; // a second, what the match's character has on 26.30
	constexpr float Maximum = 100.f; // only where the game has none itself; a guess

	struct FValue { void* VFTable; float Base, Current; };

	struct FSeen
	{
		int Index = -1; // of the attribute set
		float Stamina = -1.f;
		float LoggedRegen = -1.f, LoggedMax = -1.f;
		int LoggedPhase = -1;
	};

	inline FValue* Find(UObject* Set, const char* Name)
	{
		int Offset = Set->GetOffset(Name, false);
		return Offset > 0 ? (FValue*)(__int64(Set) + Offset) : nullptr;
	}

	inline void Write(FValue* Value, float Number)
	{
		Value->Base = Value->Current = Number;
	}

	// Once a second for each player. True if something was changed.
	inline bool Tick(UObject* ASC, int Phase, const char* Side, const std::string& Who)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nolobbystamina") != std::string::npos;
		static std::map<UObject*, FSeen> AllSeen; // by attribute set, only compared
		static FLogBudget Budget{ 12 };
		int SetsOffset = ASC && !bOff ? ASC->GetOffset("SpawnedAttributes", false) : -1;

		if (SetsOffset == -1)
			return false;

		bool bChanged = false;
		auto& Sets = ASC->Get<TArray<UObject*>>(SetsOffset);

		for (int i = 0; i < Sets.Num(); ++i)
		{
			auto Set = Sets.at(i);
			auto Regen = Set ? Find(Set, "StaminaRegenRate") : nullptr;
			auto Stamina = Regen ? Find(Set, "Stamina") : nullptr;
			auto Max = Regen ? Find(Set, "MaxStamina") : nullptr;

			if (!Stamina || !Max)
				continue;

			auto& Seen = AllSeen[Set];

			if (Seen.Index != Set->InternalIndex)
			{
				Seen = {};
				Seen.Index = Set->InternalIndex;
			}

			// What the game itself has, in the lobby and later, to compare the two.
			if ((Seen.LoggedPhase != Phase || Seen.LoggedRegen != Regen->Current || Seen.LoggedMax != Max->Current) && Budget.Take())
			{
				LOG_INFO(LogDev, "Lobby stamina ({}): {} in phase {} has {:.2f} of {:.2f}, refill {:.2f}.", Side, Who, Phase, Stamina->Current, Max->Current, Regen->Current);
				Seen.LoggedPhase = Phase;
				Seen.LoggedRegen = Regen->Current;
				Seen.LoggedMax = Max->Current;
			}

			if (Phase != 2 /* Warmup */)
				continue;

			bool bEmpty = false;

			if (Max->Current <= 0.f)
			{
				Write(Max, Maximum);
				bEmpty = true;
			}

			if (Regen->Current <= 0.f)
			{
				Write(Regen, Refill);
				bEmpty = true;
			}

			if (bEmpty)
			{
				Write(Stamina, Max->Current);
				bChanged = true;
				LOG_INFO(LogDev, "Lobby stamina ({}): filled in for {}: {:.0f}, refill {:.2f}.", Side, Who, Max->Current, Regen->Current);
			}
			// The number stood still since the last look, so nothing refills it. A sprint makes it fall, and the game's own refill makes it rise.
			else if (Stamina->Current < Max->Current && Stamina->Current == Seen.Stamina)
			{
				Write(Stamina, (std::min)(Max->Current, Stamina->Current + Regen->Current));
				bChanged = true;
			}

			Seen.Stamina = Stamina->Current;
		}

		return bChanged;
	}

#ifdef CLIENT_ONLY
	inline void TickLocal(int (*GetPhase)())
	{
		static ULONGLONG Next = 0;

		if (Fortnite_Version < 20.f || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;
		auto Controller = SelfTest::GetLocalPC();
		auto State = Controller ? SelfTest::GetObjectProp(Controller, "PlayerState") : nullptr;
		auto ASC = State ? SelfTest::GetObjectProp(State, "AbilitySystemComponent") : nullptr;

		auto Pawn = Controller ? SelfTest::GetObjectProp(Controller, "Pawn") : nullptr;

		if (ASC && Pawn)
		{
			Tick(ASC, GetPhase(), "player's game", "you");
			SprintEnergy::Tick(Controller, Pawn, State, ASC, GetPhase(), "player's game");
		}
	}
#endif
}
