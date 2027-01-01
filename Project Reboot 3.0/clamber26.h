#pragma once

// 25.30, 26.30 and 27.11: mantling.
//
// On 25.30 (and 27.11, where the server never got a request either) the player's game never even tries: it waits for the pawn to pass on that the jump key went down or up, which it doesn't
// (04:40 match on 27 December). So the client part does that (TickLocal). The rest is for the server, first made for 26.30. Main cause there: the server's copy of the player was already in the climbing state before the first request.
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
#include "selftest.h"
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

	inline bool Is2711()
	{
		static bool b2711 = RvaOnBuild(27.11, 1) != 0;
		return b2711;
	}

	// Where the component keeps these, on 27.11, 28.00 and 30.00 read from their code.
	inline int Pick(int On30, int On28, int On2711, int Before) { return Is3000() ? On30 : Is2800() ? On28 : Is2711() ? On2711 : Before; }
	inline int GetMaxDistanceOffset() { return Pick(0x288, 0x288, 0x288, 0x270); } // ServerValidatePlayerMaxDistance
	inline int GetEnabledOffset() { return Pick(0x1D8, 0x1D8, 0x1E0, 0x1C8); } // ClamberingEnabled
	inline int GetHeldOffset() { return Pick(0xE38, 0xDB8, 0xCD0, 0xB48); } // whether the component thinks the key is down
	inline int GetTeleportTimeOffset() { return Pick(0xC60, 0xBE0, 0xAE8, 0x990); }
	constexpr double FallbackMaxDistance = 500.0;

	// The character that climbs, or null. (+0x158 looked like it, but holds other things too: that crashed the 14:43 run.)
	inline AActor* GetPawn(uint8* Component)
	{
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		auto Owner = *(AActor**)(Component + OwnerOffset);
		return Owner && PawnClass && Owner->IsA(PawnClass) ? Owner : nullptr;
	}

	// The climbing code is a plugin of its own, at least on 26.30. (Until 1 January 2027 we only looked in FortniteGame and never found it.)
	inline UClass* FindClass()
	{
		auto Class = FindObject<UClass>(L"/Script/ClamberingCodeRuntime.ClamberingComponent");
		return Class ? Class : FindObject<UClass>(L"/Script/FortniteGame.ClamberingComponent");
	}

	inline UFunction* FindFunction(const std::string& Name)
	{
		auto Function = FindObject<UFunction>("/Script/ClamberingCodeRuntime.ClamberingComponent." + Name);
		return Function ? Function : FindObject<UFunction>("/Script/FortniteGame.ClamberingComponent." + Name);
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
		return bPlayer ? PlayerLines.Take() : BotLines++ < 12; // "ClientRPC: ServerStartClambering" lines without a "requested" line are bots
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
			auto Limit = (FScalable*)(Component + GetMaxDistanceOffset());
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

	// Mantling is on when a number is 1 or more, which may come from a table that isn't there. Returns whether we turned it on.
	inline bool EnableIfOff(uint8* Component)
	{
		const int EnabledOffset = GetEnabledOffset(); // value; table at +8; names of 4 bytes for its row at +0x10 and the kind of table at +0x14
		static UFunction* Function = nullptr;

		if (!Function)
			Function = FindFunction("IsClamberingEnabled");

		static FLogBudget Budget{ 6 };
		bool bEnabled[16]{};

		if (!Function)
			return false;

		((UObject*)Component)->ProcessEvent(Function, bEnabled);

		if (bEnabled[0])
			return false;

		auto Value = (float*)(Component + EnabledOffset);

		if (Budget.Take())
			LOG_INFO(LogDev, "Clamber: it was off for {} (value {}, table {}), turning it on.", GetName(Component), *Value, *(void**)(Component + EnabledOffset + 8) ? "yes" : "no");

		*Value = 1.f;
		*(void**)(Component + EnabledOffset + 8) = nullptr;
		*(uint64*)(Component + EnabledOffset + 0x10) = 0;
		return true;
	}

	// The player's game: hands Space to the climbing component. ("Clamber:" lines in console.log) First for 25.30 and 27.11. On 26.30 the
	// game did it itself on 26 December, but in the match of 31 December (15:37, 040868f) it never asked the server for a climb.
	inline void TickLocal()
	{
		static bool bWasDown = false;
		static UObject* LastPawn = nullptr;
		static uint8* Component = nullptr;
		static FLogBudget Budget{ 30 };

		if (!RvaOnBuild(25.30, 1) && !RvaOnBuild(26.30, 1) && !Is2711() && !Is2800() && !RvaOnBuild(30.00, 1))
			return;

		DWORD Foreground = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &Foreground);
		bool bDown = Foreground == GetCurrentProcessId() && (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;

		if (bDown == bWasDown)
			return;

		bWasDown = bDown;
		static UClass* Class = nullptr;
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		static UFunction* Function = nullptr;

		if (!Class || !Function) // may be loaded later
		{
			Class = FindClass();
			Function = FindFunction("HandleOwnerJumpInput");
		}

		SelfTest::Params GetComponent("/Script/Engine.Actor.GetComponentByClass");
		auto Pawn = SelfTest::GetLocalPawn();

		if (!Pawn || !PawnClass || !Pawn->IsA(PawnClass))
			return;

		Component = Class && GetComponent.Set<UClass*>("ComponentClass", Class).Call(Pawn) ? (uint8*)GetComponent.Get<UObject*>("ReturnValue", nullptr) : nullptr;

		if (Pawn != LastPawn)
		{
			LastPawn = Pawn;
			LOG_INFO(LogDev, "Clamber: {} has {} component, its key function is {}.", Pawn->GetName(), Component ? "a climbing" : "NO climbing", Function ? "there" : "missing");
		}

		if (!Component || !Function)
			return;

		if (CarBody26::GetCar(Pawn)) // Space does other things there
			return;

		EnableIfOff(Component);
		bool bHeld = Component[GetHeldOffset()] != 0;
		int Before = Component[LocalStateOffset];

		// Stuck in the climbing state without climbing, as on the server (StartHook): no new climb can start from there.
		if (auto SetState = (void(__fastcall*)(uint8*, uint8))RvaOnBuild(26.30, 0x25B3908); SetState && bDown && Before == 2 && Hop26::ReadCustomMode(Pawn) != 21)
		{
			SetState(Component, 0);

			if (Budget.Take())
				LOG_INFO(LogDev, "Clamber: stuck in the climbing state, put back to {}.", (int)Component[LocalStateOffset]);
		}

		bool Params[16]{ bDown };
		((UObject*)Component)->ProcessEvent(Function, Params); // does nothing if it knew already

		if (bDown && Budget.Take())
			LOG_INFO(LogDev, "Clamber: Space, the game had{} passed it on, state {} -> {}.", bHeld ? "" : " NOT", Before, (int)Component[LocalStateOffset]);
	}

	// UClamberingComponent::ServerStartClambering_Implementation(targeting data, client's last teleport time)
	inline void(__fastcall* StartOriginal)(uint8* Component, void* Targeting, double ClientLastTeleportTime) = nullptr;

	inline void __fastcall StartHook(uint8* Component, void* Targeting, double ClientLastTeleportTime)
	{
		static bool bDescribed = false;

		EnableIfOff(Component);

		if (!bDescribed && RvaOnBuild(26.30, 1))
		{
			bDescribed = true;
			LOG_INFO(LogDev, "Clamber: enabled {}, max distance {}, fail delay {}, start delay {}.", Describe(Component, 0x1C8), Describe(Component, GetMaxDistanceOffset()),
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
			LOG_INFO(LogDev, "Clamber: {}: requested, state {} -> {}, teleport time {:.2f} (server {:.2f}).", GetName(Component), Before, (int)Component[StateOffset], ClientLastTeleportTime, *(double*)(Component + GetTeleportTimeOffset()));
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
		auto ValidateAddr = RvaOnBuild(26.30, 0x99F6EBC) | RvaOnBuild(25.30, 0xA4A35E8) | RvaOnBuild(27.11, 0xB19C8B0) | RvaOnBuild(28.00, 0xA87F134) | RvaOnBuild(30.00, 0xB7A34D8);

		if (!ValidateAddr)
			return;

		bool bValidate = Hooking::MinHook::Hook((PVOID)ValidateAddr, (PVOID)ValidateHook, (PVOID*)&ValidateOriginal, "ClamberValidate");
		bool bStart = Hooking::MinHook::Hook((PVOID)(RvaOnBuild(26.30, 0x99F41F8) | RvaOnBuild(25.30, 0xA4A2064) | RvaOnBuild(27.11, 0xB199694) | RvaOnBuild(28.00, 0xA87BF58) | RvaOnBuild(30.00, 0xB79FC24)), (PVOID)StartHook, (PVOID*)&StartOriginal, "ServerStartClambering");
		bool bTimer = Hooking::MinHook::Hook((PVOID)(RvaOnBuild(26.30, 0x99F57F8) | RvaOnBuild(25.30, 0xA4A2A0C) | RvaOnBuild(27.11, 0xB19B010) | RvaOnBuild(28.00, 0xA87D908) | RvaOnBuild(30.00, 0xB7A1774)), (PVOID)TimerHook, (PVOID*)&TimerOriginal, "ClamberTimer");
		bool bState = Hooking::MinHook::Hook((PVOID)(RvaOnBuild(26.30, 0x25B3908) | RvaOnBuild(25.30, 0x1C42D38) | RvaOnBuild(27.11, 0x1A5DB50) | RvaOnBuild(28.00, 0x27404C4) | RvaOnBuild(30.00, 0x333C934)), (PVOID)SetStateHook, (PVOID*)&SetStateOriginal, "ClamberSetState");
		LOG_INFO(LogDev, "Clamber: hooks installed (check {}, start {}, timer {}, state {}).", bValidate, bStart, bTimer, bState);
	}
}
