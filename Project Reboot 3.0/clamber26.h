#pragma once

// 26.30: mantling. Main cause: the server's copy of the player was already in the climbing state before the first request.
// Entering a state twice does nothing, so no climb started, and only a climb ends the state. StartHook puts it back first.
//
// Before that was known: the client finds a ledge, starts the climb and asks the server (ServerStartClambering), which checks the
// request and never starts it. The likely reason: the check compares the player's distance to the ledge with a limit from
// the ClamberingContentGameData table. That table isn't registered on our server, and the game then uses the bare
// multiplier, 1 cm. Log what the check says, and give the limit a usable value when that is all that is wrong.

#include "reboot.h"
#include "Actor.h"
#include "carbody26.h"
#include "finder.h"
#include "hooking.h"
#include "hop26.h"
#include <intrin.h>
#include <cmath>
#include <format>
#include <string>

namespace Clamber26
{
	constexpr int LocalStateOffset = 0xB0; // 0 idle, 1 looking for a ledge, 2 climbing, 3 failed
	constexpr int StateOffset = 0xB1; // ReplicatedClamberingState
	constexpr int TargetLocationOffset = 0xC8; // in the locked targeting data, 3 doubles
	constexpr int OwnerOffset = 0x90;
	constexpr int MaxDistanceOffset = 0x270; // ServerValidatePlayerMaxDistance
	constexpr double FallbackMaxDistance = 500.0;

	// The character that climbs, or null. (+0x158 looked like it, but holds other things too: that crashed the 14:43 run.)
	inline AActor* GetPawn(uint8* Component)
	{
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		auto Owner = *(AActor**)(Component + OwnerOffset);
		return Owner && PawnClass && Owner->IsA(PawnClass) ? Owner : nullptr;
	}

	struct FScalable
	{
		float Value;
		int Pad;
		UObject* CurveTable;
		FName RowName;
		FName RegistryType;
	};

	inline std::string Describe(uint8* Component, int Offset)
	{
		auto Scalable = (FScalable*)(Component + Offset);
		return std::format("{} (table {}, row {}, registry {})", Scalable->Value, Scalable->CurveTable ? Scalable->CurveTable->GetName() : "none",
			Scalable->RowName.ToString(), Scalable->RegistryType.ToString());
	}

	// Bots climb a lot, so they get few lines of their own and can't use up the players'.
	inline bool ShouldLog(uint8* Component)
	{
		static auto PlayerControllerClass = FindObject<UClass>(L"/Script/Engine.PlayerController");
		static FLogBudget PlayerLines{ 60 };
		static int BotLines = 0;
		auto Pawn = GetPawn(Component);

		if (!Pawn)
			return BotLines++ < 12;

		static int ControllerOffset = Pawn->GetOffset("Controller", false);
		auto Controller = ControllerOffset > 0 ? Pawn->Get<UObject*>(ControllerOffset) : nullptr;
		bool bPlayer = Controller && PlayerControllerClass && Controller->IsA(PlayerControllerClass);
		return bPlayer ? PlayerLines.Take() : BotLines++ < 12;
	}

	inline std::string GetName(uint8* Component)
	{
		auto Pawn = GetPawn(Component);
		return Pawn ? Pawn->GetName() : "nobody";
	}

	inline double GetDistance(uint8* Component)
	{
		auto Pawn = GetPawn(Component);

		if (!Pawn)
			return -1.0;

		auto Location = Pawn->GetActorLocation();
		auto Target = (double*)(Component + TargetLocationOffset);
		return std::sqrt(std::pow(Location.X - Target[0], 2) + std::pow(Location.Y - Target[1], 2) + std::pow(Location.Z - Target[2], 2));
	}

	// Returns why the climb may not start, 0 if it may. 7: the player was teleported, 8: too far from the ledge, 10: not allowed.
	inline int(__fastcall* ValidateOriginal)(uint8* Component) = nullptr;

	inline int __fastcall ValidateHook(uint8* Component)
	{
		int Result = ValidateOriginal(Component) & 0xFF;
		int First = Result;
		double Distance = GetDistance(Component);

		if (Result == 8 && Distance >= 0.0 && Distance <= FallbackMaxDistance)
		{
			auto Limit = (FScalable*)(Component + MaxDistanceOffset);
			Limit->Value = (float)FallbackMaxDistance;
			Limit->CurveTable = nullptr;
			Limit->RowName = FName(0); // No row: the game uses the value as it is.
			Result = ValidateOriginal(Component) & 0xFF;
		}

		if (ShouldLog(Component))
			LOG_INFO(LogDev, "Clamber: {}: the check says {}{}, {:.0f} cm from the ledge.", GetName(Component), First, First != Result ? std::format(", and {} with a usable distance limit", Result) : "", Distance);

		return Result;
	}

	// Every change of the climbing state. It does nothing when the state is the same already.
	inline void(__fastcall* SetStateOriginal)(uint8* Component, uint8 State) = nullptr;

	inline void __fastcall SetStateHook(uint8* Component, uint8 State)
	{
		int Before = Component[LocalStateOffset];
		auto From = __int64(_ReturnAddress()) - __int64(GetModuleHandleW(0));
		SetStateOriginal(Component, State);

		if (ShouldLog(Component))
			LOG_INFO(LogDev, "Clamber: {}: state {} -> {} (wanted {}), from 0x{:x}.", GetName(Component), Before, (int)Component[LocalStateOffset], (int)State, From);
	}

	// UClamberingComponent::ServerStartClambering_Implementation(targeting data, client's last teleport time)
	inline void(__fastcall* StartOriginal)(uint8* Component, void* Targeting, double ClientLastTeleportTime) = nullptr;

	inline void __fastcall StartHook(uint8* Component, void* Targeting, double ClientLastTeleportTime)
	{
		static bool bDescribed = false;

		if (!bDescribed)
		{
			bDescribed = true;
			LOG_INFO(LogDev, "Clamber: enabled {}, max distance {}, fail delay {}, start delay {}.", Describe(Component, 0x1C8), Describe(Component, MaxDistanceOffset),
				Describe(Component, 0x248), Describe(Component, 0x8E0));
		}

		// Stuck in the climbing state without climbing (SynchedAction, 21, is the movement mode of a climb).
		auto Pawn = GetPawn(Component);

		if (SetStateOriginal && Component[LocalStateOffset] == 2 && Pawn && Hop26::ReadCustomMode(Pawn) != 21)
			SetStateHook(Component, 0);

		// Climbing out of a car throws the player off without the steps of getting out, and they fell through the map (03:41 on 25 December).
		if (Pawn && CarBody26::GetCar(Pawn))
		{
			if (ShouldLog(Component))
				LOG_INFO(LogDev, "Clamber: {} is in a car, so no climbing.", GetName(Component));

			return;
		}

		int Before = Component[StateOffset];
		StartOriginal(Component, Targeting, ClientLastTeleportTime);

		if (ShouldLog(Component))
			LOG_INFO(LogDev, "Clamber: {}: requested, state {} -> {}, teleport time {:.2f} (server {:.2f}).", GetName(Component), Before, (int)Component[StateOffset], ClientLastTeleportTime, *(double*)(Component + 0x990));
	}

	// Runs when the start timer is up.
	inline void(__fastcall* TimerOriginal)(uint8* Component) = nullptr;

	inline void __fastcall TimerHook(uint8* Component)
	{
		int Before = Component[StateOffset];
		TimerOriginal(Component);

		if (ShouldLog(Component))
			LOG_INFO(LogDev, "Clamber: {}: timer done, state {} -> {}.", GetName(Component), Before, (int)Component[StateOffset]);
	}

	inline void Install()
	{
		auto ValidateAddr = RvaOnBuild(26.30, 0x99F6EBC);

		if (!ValidateAddr)
			return;

		bool bValidate = Hooking::MinHook::Hook((PVOID)ValidateAddr, (PVOID)ValidateHook, (PVOID*)&ValidateOriginal, "ClamberValidate");
		bool bStart = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x99F41F8), (PVOID)StartHook, (PVOID*)&StartOriginal, "ServerStartClambering");
		bool bTimer = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x99F57F8), (PVOID)TimerHook, (PVOID*)&TimerOriginal, "ClamberTimer");
		bool bState = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x25B3908), (PVOID)SetStateHook, (PVOID*)&SetStateOriginal, "ClamberSetState");
		LOG_INFO(LogDev, "Clamber: hooks installed (check {}, start {}, timer {}, state {}).", bValidate, bStart, bTimer, bState);
	}
}
