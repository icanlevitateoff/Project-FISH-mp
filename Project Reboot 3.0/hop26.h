#pragma once

// 26.30, server and client: hopping out of a slide or the water. The client refuses the jump before it asks the server,
// because the character class only allows jumping while walking or falling. Allow it in those two modes on both sides: the
// client's move carries the jump, and the server plays the same jump back.

#include "reboot.h"
#include "Object.h"
#include "Class.h"
#include "finder.h"
#include "hooking.h"

namespace Hop26
{
	inline int GetCustomMode(const char* Name)
	{
		static auto Enum = FindObject<UEnum>("/Script/FortniteGame.EFortCustomMovement");
		return Enum ? (int)Enum->GetValue(Name) : -1;
	}

	inline UObject* GetMovement(UObject* Pawn)
	{
		static int Offset = Pawn->GetOffset("CharacterMovement", false);
		return Offset != -1 ? Pawn->Get<UObject*>(Offset) : nullptr;
	}

	// The mode's own number while the character slides, swims, grinds and so on. -1 while it walks or falls.
	inline int ReadCustomMode(UObject* Pawn)
	{
		auto Movement = GetMovement(Pawn);
		static int ModeOffset = Movement ? Movement->GetOffset("MovementMode", false) : -1;
		static int CustomOffset = Movement ? Movement->GetOffset("CustomMovementMode", false) : -1;

		if (!Movement || ModeOffset == -1 || CustomOffset == -1 || Movement->Get<uint8>(ModeOffset) != 6 /* MOVE_Custom */)
			return -1;

		return Movement->Get<uint8>(CustomOffset);
	}

	inline bool IsSlidingOrSwimming(UObject* Pawn)
	{
		static int Sliding = GetCustomMode("::Sliding"), Swimming = GetCustomMode("::SurfaceSwimming");
		int Mode = ReadCustomMode(Pawn);
		return Mode != -1 && (Mode == Sliding || Mode == Swimming);
	}

	inline bool(__fastcall* CanJumpOriginal)(UObject* Pawn) = nullptr;

	inline bool __fastcall CanJumpHook(UObject* Pawn)
	{
		if (CanJumpOriginal(Pawn))
			return true;

		// Players only: bots have an AI controller, and other players' characters have none on a client.
		static auto PlayerControllerClass = FindObject<UClass>(L"/Script/Engine.PlayerController");
		static int ControllerOffset = Pawn->GetOffset("Controller", false);
		auto Controller = ControllerOffset != -1 ? Pawn->Get<UObject*>(ControllerOffset) : nullptr;

		if (!Controller || !PlayerControllerClass || !Controller->IsA(PlayerControllerClass) || !IsSlidingOrSwimming(Pawn))
			return false;

		static int Logged = 0;

		if (Logged++ < 20)
			LOG_INFO(LogInit, "[Hop] {} may jump out of custom movement mode {}.", Pawn->GetName(), ReadCustomMode(Pawn));

		return true;
	}

	inline void Install()
	{
		auto CanJumpAddr = RvaOnBuild(26.30, 0x87C0664);

		if (!CanJumpAddr)
			return;

		bool bHooked = Hooking::MinHook::Hook((PVOID)CanJumpAddr, (PVOID)CanJumpHook, (PVOID*)&CanJumpOriginal, "CanJump");
		LOG_INFO(LogInit, "[Hop] jumping out of slides and water: hook {}, sliding is {}, swimming is {}.", bHooked, GetCustomMode("::Sliding"), GetCustomMode("::SurfaceSwimming"));
	}
}
