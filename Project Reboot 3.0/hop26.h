#pragma once

// 26.30, server and client: hopping out of a slide or the water, or off a grind rail. The client refuses the jump before it asks the server,
// because the character class only allows jumping while walking or falling. Allow it in those modes on both sides: the
// client's move carries the jump, and the server plays the same jump back.

#include "reboot.h"
#include "Object.h"
#include "Class.h"
#include "finder.h"
#include "hooking.h"
#include <algorithm>
#include <string>

namespace Hop26
{
	inline int GetCustomMode(const char* Name)
	{
		static auto Enum = FindObject<UEnum>("/Script/FortniteGame.EFortCustomMovement");
		int Value = Enum ? (int)Enum->GetValue(Name) : -1;

		if (Value == -1) // 26.30's own numbers
			Value = std::string(Name) == "::Sliding" ? 17 : std::string(Name) == "::Grinding" ? 10 : 12;

		return Value;
	}

	inline UObject* GetMovement(UObject* Pawn)
	{
		static int Offset = Pawn->GetOffset("CharacterMovement", false);
		return Offset != -1 ? Pawn->Get<UObject*>(Offset) : nullptr;
	}

	// The upward speed. The client part of fishmp.dll is built with vectors of floats (FVector), but 26.30's hold doubles.
	inline double* GetUpwardSpeed(UObject* Movement)
	{
		static int Offset = Movement->GetOffset("Velocity", false);
		return Offset != -1 ? (double*)(__int64(Movement) + Offset) + 2 : nullptr;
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

	// Sliding, swimming, or on a grind rail.
	inline bool IsInHopMode(UObject* Pawn)
	{
		static int Sliding = GetCustomMode("::Sliding"), Swimming = GetCustomMode("::SurfaceSwimming"), Grinding = GetCustomMode("::Grinding");
		int Mode = ReadCustomMode(Pawn);
		return Mode != -1 && (Mode == Sliding || Mode == Swimming || Mode == Grinding);
	}

	// Players only: bots have an AI controller, and other players' characters have none on a client.
	inline bool IsHoppingPlayer(UObject* Pawn)
	{
		static auto PlayerControllerClass = FindObject<UClass>(L"/Script/Engine.PlayerController");
		static int ControllerOffset = Pawn->GetOffset("Controller", false);
		auto Controller = ControllerOffset != -1 ? Pawn->Get<UObject*>(ControllerOffset) : nullptr;
		return Controller && PlayerControllerClass && Controller->IsA(PlayerControllerClass) && IsInHopMode(Pawn);
	}

	// ACharacter::CanJump, which the jump ability, the key handling and the movement code all ask.
	inline bool(__fastcall* CanJumpOriginal)(UObject* Pawn) = nullptr;

	inline bool __fastcall CanJumpHook(UObject* Pawn)
	{
		return CanJumpOriginal(Pawn) || IsHoppingPlayer(Pawn);
	}

	// The movement component's DoJump. The one for sliding may refuse: then do what the engine's own jump does, go up and fall.
	// Swimming has its own branch, which says yes and stays in the water's mode, and the leap follows from there. Making the
	// player fall right then ended the leap, and the water took them back within 2 ms (12:33 on 25 December).
	inline bool(__fastcall* DoJumpOriginal)(UObject* Movement, bool bReplayingMoves, float DeltaTime) = nullptr;

	inline bool __fastcall DoJumpHook(UObject* Movement, bool bReplayingMoves, float DeltaTime)
	{
		static int PawnOffset = Movement->GetOffset("CharacterOwner", false);
		static int JumpZOffset = Movement->GetOffset("JumpZVelocity", false);
		auto Pawn = PawnOffset != -1 ? Movement->Get<UObject*>(PawnOffset) : nullptr;
		int Mode = Pawn && GetUpwardSpeed(Movement) && JumpZOffset != -1 && IsHoppingPlayer(Pawn) ? ReadCustomMode(Pawn) : -1;
		bool bJumped = DoJumpOriginal(Movement, bReplayingMoves, DeltaTime);

		if (Mode == -1)
			return bJumped;

		float JumpZ = Movement->Get<float>(JumpZOffset);
		static int Swimming = GetCustomMode("::SurfaceSwimming");
		bool bForced = ReadCustomMode(Pawn) == Mode && JumpZ > 0.f && !(bJumped && Mode == Swimming);

		if (bForced)
		{
			auto UpwardSpeed = GetUpwardSpeed(Movement);
			*UpwardSpeed = (std::max)(*UpwardSpeed, (double)JumpZ);
			auto SetMovementMode = (void(__fastcall*)(UObject*, uint8, uint8))(*(void***)Movement)[0x648 / 8];
			SetMovementMode(Movement, 3 /* MOVE_Falling */, 0);
		}

		static FLogBudget Budget{ 40 };

		if (Budget.Take())
			LOG_INFO(LogInit, "[Hop] {} jumps out of custom movement mode {}: the game's jump {}, {}.", Pawn->GetName(), Mode, bJumped ? "ran" : "refused", bForced ? "so we did it" : "nothing to add");

		return bJumped || bForced;
	}

	inline void Install()
	{
		auto CanJumpAddr = RvaOnBuild(26.30, 0x5ACCC34);

		if (!CanJumpAddr)
			return;

		bool bCanJump = Hooking::MinHook::Hook((PVOID)CanJumpAddr, (PVOID)CanJumpHook, (PVOID*)&CanJumpOriginal, "CanJump");
		bool bDoJump = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x795EB8C), (PVOID)DoJumpHook, (PVOID*)&DoJumpOriginal, "DoJump");
		LOG_INFO(LogInit, "[Hop] jumping out of slides and water: hooks {} {}, sliding is mode {}, swimming is mode {}.", bCanJump, bDoJump, GetCustomMode("::Sliding"), GetCustomMode("::SurfaceSwimming"));
	}
}
