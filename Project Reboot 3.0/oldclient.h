#pragma once

// Builds before 11.00, player's game: fixes for things the game itself stops before the server hears of them.

#include "selftest.h"
#include "mountedturret.h"

namespace OldClient
{
	// "cheat ..." only goes to the server when the player's controller has a cheat manager, and the game doesn't make one on
	// clients (4.5: 0xf7e190 returns at once). The server still decides who may use commands.
	inline void AllowCheats(UObject* PC)
	{
		static auto ControllerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		static auto CheatManagerClass = FindObject<UClass>(L"/Script/Engine.CheatManager");

		if (!ControllerClass || !CheatManagerClass || !PC->IsA(ControllerClass))
			return;

		static int ManagerOffset = PC->GetOffset("CheatManager", false);

		if (ManagerOffset == -1 || PC->Get<UObject*>(ManagerOffset))
			return;

		static int ClassOffset = PC->GetOffset("CheatClass", false);
		auto Class = ClassOffset != -1 ? PC->Get<UClass*>(ClassOffset) : nullptr;
		auto Manager = UGameplayStatics::SpawnObject(Class ? Class : CheatManagerClass, PC);
		PC->Get<UObject*>(ManagerOffset) = Manager;
		LOG_INFO(LogInit, "[Console] Cheat commands: {} for {}.", Manager ? "made a " + Manager->ClassPrivate->GetName() : "could not make a cheat manager", PC->GetName());
	}

	// 4.5: while the animation from the passenger's to the driver's seat plays, the game ignores the key to get out. A timer
	// ends that. Ends it here if the timer never does. The animation takes about a second.
	inline void EndSeatSwitch(UObject* Pawn)
	{
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		static UObject* LockedPawn = nullptr;
		static ULONGLONG LockedSince = 0;
		static int Logged = 0;

		if (std::abs(Fortnite_Version - 4.5) > 0.001 || !Pawn || !PawnClass || !Pawn->IsA(PawnClass))
		{
			LockedPawn = nullptr;
			return;
		}

		auto& bSwitching = Pawn->Get<uint8>(0x10C0);
		auto Time = GetTickCount64();

		if (!bSwitching)
		{
			if (LockedPawn == Pawn && Logged++ < 50)
				LOG_INFO(LogInit, "[Vehicle] Seat switch done after about {} ms.", Time - LockedSince);

			LockedPawn = nullptr;
			return;
		}

		if (LockedPawn != Pawn)
		{
			LockedPawn = Pawn;
			LockedSince = Time;
		}
		else if (Time - LockedSince > 3000)
		{
			bSwitching = 0;
			LockedPawn = nullptr;
			LOG_WARN(LogInit, "[Vehicle] The seat switch never ended, the key to get out works again now.");
		}
	}

	// Called about 10 times a second on the game thread.
	inline void Tick()
	{
		if (Fortnite_Version >= 11)
			return;

		auto PC = SelfTest::GetLocalPC();
		auto Pawn = SelfTest::GetLocalPawn();

		if (PC)
			AllowCheats(PC);

		EndSeatSwitch(Pawn);
		MountedTurret::Tick(Pawn ? Cast<AFortPlayerPawn>(Pawn) : nullptr, PC, false);
	}
}
