#pragma once

// 25.30, the player's game: abilities only run for whoever controls the character, and the game looks that up once, when it sets up the
// character's ability system. In the lobby that can happen a frame before the character has its controller, and then the game
// answers every swing, shot and slide with "BAD NETWORKING MODE!" until the next character (02:47 run, 27 December). Set it up once
// more a moment after the controller is there, as the game itself does when the order is right. ("[Abilities]" lines in console.log)

#include "reboot.h"
#include "selftest.h"

namespace AbilityInit26
{
	using InitFn = void(__fastcall*)(UObject* ASC, UObject* Owner, UObject* Avatar);

	// Nothing with a destructor may live in this frame.
	inline bool TryInit(InitFn Init, UObject* ASC, UObject* Owner, UObject* Avatar)
	{
		__try
		{
			Init(ASC, Owner, Avatar);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline void TickLocal()
	{
		static auto Init = (InitFn)RvaOnBuild(25.30, 0x19C53F8); // UFortAbilitySystemComponentAthena::InitAbilityActorInfo
		static int PawnIndex = -1;
		static ULONGLONG Since = 0;
		static bool bDone = false;

		if (!Init)
			return;

		auto Controller = SelfTest::GetLocalPC();
		auto Pawn = Controller ? SelfTest::GetObjectProp(Controller, "Pawn") : nullptr;

		if (!Pawn)
		{
			PawnIndex = -1;
			return;
		}

		if (Pawn->InternalIndex != PawnIndex)
		{
			PawnIndex = Pawn->InternalIndex;
			Since = GetTickCount64();
			bDone = false;
		}

		if (bDone || GetTickCount64() - Since < 500)
			return;

		static auto ComponentClass = FindObject<UClass>(L"/Script/FortniteGame.FortAbilitySystemComponentAthena");
		auto State = SelfTest::GetObjectProp(Pawn, "PlayerState");
		auto ASC = State ? SelfTest::GetObjectProp(State, "AbilitySystemComponent") : nullptr;

		if (SelfTest::GetObjectProp(Pawn, "Controller") != Controller || !State || !ASC || !ComponentClass || !ASC->IsA(ComponentClass))
			return; // not everything has arrived yet

		bDone = true;
		bool bWorked = TryInit(Init, ASC, State, Pawn);
		LOG_INFO(LogDev, "[Abilities] set up {} for {} once more: {}.", ASC->GetName(), Pawn->GetName(), bWorked ? "done" : "crashed");
	}
}
