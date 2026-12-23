#pragma once

// 26.30: mantling. The client finds a ledge, starts the climb and asks the server (ServerStartClambering), which checks the
// request and never starts it. The likely reason: the check compares the player's distance to the ledge with a limit from
// the ClamberingContentGameData table. That table isn't registered on our server, and the game then uses the bare
// multiplier, 1 cm. Log what the check says, and give the limit a usable value when that is all that is wrong.

#include "reboot.h"
#include "Actor.h"
#include "finder.h"
#include "hooking.h"
#include <cmath>
#include <format>
#include <string>

namespace Clamber26
{
	constexpr int StateOffset = 0xB1; // ReplicatedClamberingState
	constexpr int TargetLocationOffset = 0xC8; // in the locked targeting data, 3 doubles
	constexpr int PawnOffset = 0x158;
	constexpr int MaxDistanceOffset = 0x270; // ServerValidatePlayerMaxDistance
	constexpr double FallbackMaxDistance = 500.0;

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
		static int PlayerLines = 0, BotLines = 0;
		auto Pawn = *(AActor**)(Component + PawnOffset);
		static int ControllerOffset = Pawn ? Pawn->GetOffset("Controller", false) : -1;
		auto Controller = Pawn && ControllerOffset > 0 ? Pawn->Get<UObject*>(ControllerOffset) : nullptr;
		bool bPlayer = Controller && PlayerControllerClass && Controller->IsA(PlayerControllerClass);
		return bPlayer ? PlayerLines++ < 200 : BotLines++ < 12;
	}

	inline std::string GetName(uint8* Component)
	{
		auto Pawn = *(AActor**)(Component + PawnOffset);
		return Pawn ? Pawn->GetName() : "nobody";
	}

	inline double GetDistance(uint8* Component)
	{
		auto Pawn = *(AActor**)(Component + PawnOffset);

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
		LOG_INFO(LogDev, "Clamber: hooks installed (check {}, start {}, timer {}).", bValidate, bStart, bTimer);
	}
}
