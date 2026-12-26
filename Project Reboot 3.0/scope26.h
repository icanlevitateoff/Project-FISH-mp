#pragma once

// 26.30: scoped sniper kills. The game calls every sniper kill a "no scope" unless it knows the shooter was aiming, and a player's
// own game never told our server (all 6 sniper kills on 26 December). So the player's game (console part) reports each time they
// start or stop aiming, and the server looks back at the moment of the shot.

#include "reboot.h"
#include "selftest.h"
#include "ActorComponent.h"
#include <cmath>
#include <map>
#include <vector>

namespace Scope26
{
	constexpr int Message = 0x5C09E000; // no ability has this number; + 1 while aiming
	constexpr ULONGLONG Forget = 8000;

	struct FChange
	{
		ULONGLONG At;
		bool bAiming;
	};

	inline std::map<int, std::vector<FChange>> Changes; // by the number of the player's ability component

	inline bool IsSupported()
	{
		static bool bSupported = std::abs(Fortnite_Version - 26.30) < 0.001;
		return bSupported;
	}

	// The game's own switch on the character. Bots have it set on the server, players on their own side.
	inline bool ReadAiming(UObject* Pawn)
	{
		static int Offset = Pawn->GetOffset("bIsTargeting", false);
		static auto Mask = Offset == -1 ? (uint8_t)0 : GetFieldMask(Pawn->GetProperty("bIsTargeting", false));
		return Offset != -1 && (*((uint8*)Pawn + Offset) & Mask) != 0;
	}

	// Server, called for every request of a player's game.
	inline void Watch(UObject* Object, UFunction* Function, void* Parameters)
	{
		static auto CancelFn = IsSupported() ? FindObject<UFunction>(L"/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility") : nullptr;

		if (!CancelFn || Function != CancelFn || !Object || !Parameters)
			return;

		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility", "AbilityToCancel", false);
		int Value = HandleOffset == -1 ? 0 : *(int*)((uint8*)Parameters + HandleOffset);

		if ((Value & ~1) != Message)
			return;

		auto Time = GetTickCount64();
		auto& List = Changes[Object->InternalIndex];

		if (!List.empty() && List.back().bAiming == ((Value & 1) != 0)) // said again, to be sure
			return;

		// Keep the last old one: it says how things were until the next.
		while (List.size() > 1 && Time - List[1].At > Forget)
			List.erase(List.begin());

		List.push_back({ Time, (Value & 1) != 0 });
		static int Logged = 0;

		if (Logged++ < 100)
			LOG_INFO(LogDev, "Scope: {} of {} {} aiming.", Object->GetName(), ((UActorComponent*)Object)->GetOwner() ? ((UActorComponent*)Object)->GetOwner()->GetName() : "nobody", Value & 1 ? "starts" : "stops");
	}

	// Server: were they aiming when they fired the bullet that hit now, this far away? The bullet's speed isn't known exactly.
	inline bool WasAiming(UObject* Pawn, UObject* PlayerState, double Distance)
	{
		if (!Pawn || ReadAiming(Pawn))
			return Pawn != nullptr;

		auto ASC = PlayerState ? SelfTest::GetObjectProp(PlayerState, "AbilitySystemComponent") : nullptr;
		auto Found = ASC ? Changes.find(ASC->InternalIndex) : Changes.end();

		if (Found == Changes.end())
			return false;

		auto Now = (double)GetTickCount64();
		double From = Now - Distance / 25000.0 * 1000.0 - 150.0, To = Now - Distance / 70000.0 * 1000.0;
		auto& List = Found->second;

		for (size_t i = 0; i < List.size(); ++i)
		{
			double End = i + 1 < List.size() ? (double)List[i + 1].At : Now + 1.0;

			if (List[i].bAiming && (double)List[i].At <= To && End >= From)
				return true;
		}

		return false;
	}

	// Server: the game's cause of death, corrected.
	inline int FixCause(int Cause, UObject* Pawn, UObject* PlayerState, double Distance)
	{
		constexpr int Sniper = 6, SniperNoScope = 7; // EDeathCause of 26.30

		if (!IsSupported() || Cause != SniperNoScope)
			return Cause;

		bool bAiming = WasAiming(Pawn, PlayerState, Distance);
		LOG_INFO(LogDev, "Scope: sniper kill by {} from {:.0f} m, {}.", Pawn ? Pawn->GetName() : "nobody", Distance / 100.0, bAiming ? "aiming" : "not aiming, a no scope");
		return bAiming ? Sniper : SniperNoScope;
	}

	// The player's game, every frame.
	inline void TickLocal()
	{
		static bool bWas = false;
		static UObject* LastASC = nullptr;
		static ULONGLONG ChangedAt = 0;
		static int Repeats = 0;

		if (!IsSupported())
			return;

		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		auto Pawn = SelfTest::GetLocalPawn();
		auto ASC = Pawn && PawnClass && Pawn->IsA(PawnClass) ? SelfTest::GetASC() : nullptr;

		if (!ASC)
			return;

		if (ASC != LastASC) // a new match
		{
			LastASC = ASC;
			bWas = false;
		}

		bool bIs = ReadAiming(Pawn);

		// Said again after a moment: one of six never arrived (19:36 on 26 December).
		if (bIs == bWas)
		{
			if (ChangedAt && Repeats < 2 && GetTickCount64() - ChangedAt > (Repeats ? 1000 : 250))
			{
				++Repeats;
				SelfTest::Params("/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility").Set<int>("AbilityToCancel", Message + (bIs ? 1 : 0)).Call(ASC);
			}

			return;
		}

		bWas = bIs;
		ChangedAt = GetTickCount64();
		Repeats = 0;
		bool bTold = SelfTest::Params("/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility").Set<int>("AbilityToCancel", Message + (bIs ? 1 : 0)).Call(ASC);
		static int Logged = 0;

		if (Logged++ < 100)
			LOG_INFO(LogInit, "[Scope] {} aiming, told the server: {}.", bIs ? "started" : "stopped", bTold);
	}
}
