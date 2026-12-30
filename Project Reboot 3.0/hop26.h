#pragma once

// 25.30, 26.30 and 27.11, server and client: hopping out of a slide or the water, or off a grind rail. The client refuses the jump before it asks the server,
// because the character class only allows jumping while walking or falling. Allow it in those modes on both sides: the
// client's move carries the jump, and the server plays the same jump back.

#include "reboot.h"
#include "Object.h"
#include "Class.h"
#include "finder.h"
#include "hooking.h"
#include "UObjectArray.h"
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

	inline int GetSetMovementModeSlot() { return Is3000() ? 0x658 : Is2800() ? 0x640 : 0x648; } // in the movement component's table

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

	// The leap out of the water. While the pawn's bIsWaterJump is off, the water caps how fast a player can rise, so no jump gets
	// them out. Something in the game should turn it on for a leap. If it doesn't, do it ourselves, and turn it off again after.
	inline UObject* LeapPawn = nullptr;
	inline int LeapIndex = -1;
	inline ULONGLONG LeapAt = 0;

	inline bool IsWaterJump(UObject* Pawn, bool* bNewValue = nullptr)
	{
		static int Offset = Pawn->GetOffset("bIsWaterJump", false);

		if (Offset == -1)
			return false;

		static auto Mask = GetFieldMask(Pawn->GetProperty("bIsWaterJump", false));

		if (bNewValue)
			Pawn->SetBitfieldValue(Offset, Mask, *bNewValue);

		return Pawn->ReadBitfieldValue(Offset, Mask);
	}

	inline void StartLeap(UObject* Pawn, UObject* Movement, float JumpZ)
	{
		static FLogBudget Budget{ 20 };
		bool bAlready = IsWaterJump(Pawn), bOn = true;
		auto UpwardSpeed = GetUpwardSpeed(Movement);
		double Before = *UpwardSpeed;

		if (!bAlready)
		{
			if (!IsWaterJump(Pawn, &bOn))
				return;

			LeapPawn = Pawn;
			LeapIndex = Pawn->InternalIndex;
			LeapAt = GetTickCount64();
			*UpwardSpeed = (std::max)(Before, (double)JumpZ);
		}

		// Of the game's own leap: least and most speed, and force. Its place is only known on 26.30.
		static const float Unknown[0x18]{};
		auto Leap = RvaOnBuild(26.30, 1) ? (const float*)((uint8*)Movement + 0x40C0) : Unknown;

		if (Budget.Take())
			LOG_INFO(LogInit, "[Hop] leap out of the water: {}, going up at {:.0f}, now {:.0f}; the game's values {:.0f} {:.0f} {:.0f}.", bAlready ? "the game started it" : "we started it",
				Before, *UpwardSpeed, Leap[0], Leap[0x28 / 4], Leap[0x50 / 4]);
	}

	// Every frame. Left on, the next jump on land would count as one in the water and do nothing.
	inline void TickLeap()
	{
		if (!LeapAt || GetTickCount64() - LeapAt < 150)
			return;

		auto Item = GetItemByIndex(LeapIndex);
		bool bThere = Item && Item->Object == LeapPawn, bOff = false;
		auto Movement = bThere ? GetMovement(LeapPawn) : nullptr;
		auto UpwardSpeed = Movement ? GetUpwardSpeed(Movement) : nullptr;

		if (UpwardSpeed && *UpwardSpeed > 0.0 && GetTickCount64() - LeapAt < 1200)
			return;

		if (bThere)
		{
			IsWaterJump(LeapPawn, &bOff);
			static FLogBudget Budget{ 20 };

			if (Budget.Take())
				LOG_INFO(LogInit, "[Hop] leap over after {} ms, custom movement mode {}.", GetTickCount64() - LeapAt, ReadCustomMode(LeapPawn));
		}

		LeapAt = 0;
		LeapPawn = nullptr;
	}

	// After a jump off a grind rail the game's grinding code still finds the player on the rail and puts them back within a
	// millisecond, on both sides: 130 times in one ride (16:25 on 26 December). So no grinding for a moment after a jump.
	constexpr ULONGLONG RailPause = 900; // ms

	inline UObject* RailMovement[8]{}; // whose jump it was
	inline ULONGLONG RailJumpAt[8]{};
	inline void(__fastcall* SetMovementModeOriginal)(UObject* Movement, uint8 Mode, uint8 CustomMode) = nullptr;

	inline void __fastcall SetMovementModeHook(UObject* Movement, uint8 Mode, uint8 CustomMode)
	{
		static int Grinding = GetCustomMode("::Grinding");

		for (int i = 0; Mode == 6 && CustomMode == Grinding && i < 8; ++i)
		{
			if (RailMovement[i] == Movement && GetTickCount64() - RailJumpAt[i] < RailPause)
				return;
		}

		SetMovementModeOriginal(Movement, Mode, CustomMode);
	}

	inline void LeaveRail(UObject* Movement)
	{
		static bool bHooked = false;
		static int Next = 0;

		if (!bHooked)
		{
			bHooked = true;
			bool bDone = Hooking::MinHook::Hook((*(PVOID**)Movement)[GetSetMovementModeSlot() / 8], (PVOID)SetMovementModeHook, (PVOID*)&SetMovementModeOriginal, "SetMovementMode");
			LOG_INFO(LogInit, "[Hop] jumping off rails: hooked {}.", bDone);
		}

		int Slot = -1;

		for (int i = 0; i < 8; ++i)
		{
			if (RailMovement[i] == Movement)
				Slot = i;
		}

		if (Slot == -1)
			Slot = Next++ % 8;

		RailMovement[Slot] = Movement;
		RailJumpAt[Slot] = GetTickCount64();
	}

	// The movement component's DoJump. The one for sliding may refuse: then do what the engine's own jump does, go up and fall.
	// Swimming has its own branch, which says yes and stays in the water's mode, and the leap follows from there. Making the
	// player fall right then ended the leap, and the water took them back within 2 ms (12:33 on 25 December). See StartLeap.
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
		static int Swimming = GetCustomMode("::SurfaceSwimming"), Grinding = GetCustomMode("::Grinding");

		if (Mode == Grinding && !bReplayingMoves)
			LeaveRail(Movement);

		bool bForced = ReadCustomMode(Pawn) == Mode && JumpZ > 0.f && !(bJumped && Mode == Swimming);

		if (bForced)
		{
			auto UpwardSpeed = GetUpwardSpeed(Movement);
			*UpwardSpeed = (std::max)(*UpwardSpeed, (double)JumpZ);
			auto SetMovementMode = (void(__fastcall*)(UObject*, uint8, uint8))(*(void***)Movement)[GetSetMovementModeSlot() / 8];
			SetMovementMode(Movement, 3 /* MOVE_Falling */, 0);
		}

		if (bJumped && Mode == Swimming && !bReplayingMoves)
			StartLeap(Pawn, Movement, JumpZ);

		static FLogBudget Budget{ 40 };

		if (Budget.Take())
			LOG_INFO(LogInit, "[Hop] {} jumps out of custom movement mode {}: the game's jump {}, {}.", Pawn->GetName(), Mode, bJumped ? "ran" : "refused", bForced ? "so we did it" : "nothing to add");

		return bJumped || bForced;
	}

	// 25.30 and 27.11 have CanJump built into its callers, and all of them ask the character class (CanJumpInternal). Their DoJump isn't known, so
	// there the player's own game does what DoJumpHook does (SelfTest::TickHop), and the server takes its word for it (rails26.h).
	inline bool HasDoJump() { return DoJumpOriginal != nullptr; }

	// The player's game, for builds without the hook on DoJump: Space was pressed in this mode, and the game had its chance.
	inline void HopOurselves(UObject* Pawn, int Mode)
	{
		auto Movement = GetMovement(Pawn);
		auto UpwardSpeed = Movement ? GetUpwardSpeed(Movement) : nullptr;
		static int JumpZOffset = Movement ? Movement->GetOffset("JumpZVelocity", false) : -1;
		static int Swimming = GetCustomMode("::SurfaceSwimming"), Grinding = GetCustomMode("::Grinding");

		if (!UpwardSpeed || JumpZOffset == -1 || ReadCustomMode(Pawn) != Mode)
			return;

		float JumpZ = (std::max)(Movement->Get<float>(JumpZOffset), 420.f);

		if (Mode == Swimming)
		{
			StartLeap(Pawn, Movement, JumpZ);
			return;
		}

		if (Mode == Grinding)
			LeaveRail(Movement);

		*UpwardSpeed = (std::max)(*UpwardSpeed, (double)JumpZ);
		((void(__fastcall*)(UObject*, uint8, uint8))(*(void***)Movement)[GetSetMovementModeSlot() / 8])(Movement, 3 /* MOVE_Falling */, 0);
		static FLogBudget Budget{ 40 };

		if (Budget.Take())
			LOG_INFO(LogInit, "[Hop] {} was still in custom movement mode {}, so we made it jump: now {}.", Pawn->GetName(), Mode, ReadCustomMode(Pawn));
	}

	inline void Install()
	{
		if (auto Internal = RvaOnBuild(25.30, 0x9880F54) | RvaOnBuild(27.11, 0x9F7CCA8) | RvaOnBuild(28.00, 0x94C6F88) | RvaOnBuild(30.00, 0xA119298)) // AFortPlayerPawn's CanJumpInternal
		{
			bool bHooked = Hooking::MinHook::Hook((PVOID)Internal, (PVOID)CanJumpHook, (PVOID*)&CanJumpOriginal, "CanJumpInternal");
			LOG_INFO(LogInit, "[Hop] jumping out of slides and water: hook {}, sliding is mode {}, swimming is mode {}, rails are mode {}.", bHooked, GetCustomMode("::Sliding"),
				GetCustomMode("::SurfaceSwimming"), GetCustomMode("::Grinding"));
			return;
		}

		auto CanJumpAddr = RvaOnBuild(26.30, 0x5ACCC34);

		if (!CanJumpAddr)
			return;

		bool bCanJump = Hooking::MinHook::Hook((PVOID)CanJumpAddr, (PVOID)CanJumpHook, (PVOID*)&CanJumpOriginal, "CanJump");
		bool bDoJump = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x795EB8C), (PVOID)DoJumpHook, (PVOID*)&DoJumpOriginal, "DoJump");
		LOG_INFO(LogInit, "[Hop] jumping out of slides and water: hooks {} {}, sliding is mode {}, swimming is mode {}.", bCanJump, bDoJump, GetCustomMode("::Sliding"), GetCustomMode("::SurfaceSwimming"));
	}
}
