#pragma once

// 26.x helpers for getting changes on placed level actors (doors, chests, trees) to clients.

#include "reboot.h"
#include "Actor.h"
#include "log.h"
#include "KismetSystemLibrary.h"
#include <map>
#include <string>

namespace Net26
{
	// Placed actors start DORM_Initial, and the replication code skips DORM_Initial startup actors entirely.
	// Flush dormancy, force the actor awake, and ask for an update. Logs what it found the first few times.
	inline void WakeForReplication(AActor* Actor, const char* Why)
	{
		if (!Actor)
			return;

		static int DormancyOffset = Actor->GetOffset("NetDormancy", false);
		int Before = DormancyOffset == -1 ? -1 : Actor->Get<uint8>(DormancyOffset);

		static auto FlushNetDormancyFn = FindObject<UFunction>(L"/Script/Engine.Actor.FlushNetDormancy");

		if (FlushNetDormancyFn)
			Actor->ProcessEvent(FlushNetDormancyFn);

		int AfterFlush = DormancyOffset == -1 ? -1 : Actor->Get<uint8>(DormancyOffset);

		if (DormancyOffset != -1 && AfterFlush > 1) // DORM_DormantAll / DormantPartial / Initial -> DORM_Awake
			Actor->Get<uint8>(DormancyOffset) = 1;

		Actor->ForceNetUpdate();

		static int Logged = 0;

		if (Logged++ < 40 || std::string(Why) != "container searched" && Logged < 400)
		{
			auto Level = Actor->GetOuter();
			auto Package = Level ? Level->GetOuter() : nullptr;
			LOG_INFO(LogDev, "Net26: woke {} ({}): dormancy {} -> {} -> {}, replicates {}, startup {}, level {}", Actor->GetName(), Why, Before, AfterFlush,
				DormancyOffset == -1 ? -1 : Actor->Get<uint8>(DormancyOffset), Actor->DoesReplicate(), Actor->IsNetStartupActor(),
				Package ? Package->GetName() : (Level ? Level->GetName() : "none"));
		}
	}

	// Doors on 26.x: bDoorOpen on the actor, with OnRep_bDoorOpen to play it. NewState -1 toggles.
	// Returns false if the actor isn't a door.
	inline bool SetDoorOpen(AActor* Door, int NewState, const char* Why)
	{
		int DoorOpenOffset = Door ? Door->GetOffset("bDoorOpen", false) : -1;

		if (DoorOpenOffset == -1)
			return false;

		// One E press reached the server twice, and sprinting re-opened a door just closed: ignore toggles of the
		// same door within 0.6 s, and sprint bashes within 2 s of the last change.
		static std::map<AActor*, ULONGLONG> LastChange;
		auto NowMs = GetTickCount64();
		auto It = LastChange.find(Door);

		if (It != LastChange.end() && NowMs - It->second < (NewState == 1 && std::string(Why) == "sprint bash" ? 2000ull : 600ull))
			return true;

		auto Mask = GetFieldMask(Door->GetProperty("bDoorOpen", false));
		bool bWasOpen = Door->ReadBitfieldValue(DoorOpenOffset, Mask);
		bool bOpen = NewState == -1 ? !bWasOpen : NewState == 1;

		if (bOpen == bWasOpen)
			return true;

		Door->SetBitfieldValue(DoorOpenOffset, Mask, bOpen);
		LastChange[Door] = NowMs;

		if (auto OnRepFn = Door->FindFunction("OnRep_bDoorOpen"))
			Door->ProcessEvent(OnRepFn);

		WakeForReplication(Door, Why);
		LOG_INFO(LogInteraction, "Door {} now {} ({}).", Door->GetName(), bOpen ? "open" : "closed", Why);
		return true;
	}

	// The server streams world partition cells around players only (41 levels against 429 on the client), so placed
	// actors in every other cell (doors, chests, trees, gas pumps) are "not visible on server" and never reach the
	// client. Ask world partition to load every cell on the server instead. Runs once, as early as possible.
	inline void DisableServerStreaming()
	{
		static bool bDone = false;

		if (bDone || !GetWorld())
			return;

		bDone = true;

		for (auto Cmd : { L"wp.Runtime.EnableServerStreaming 0", L"wp.Runtime.EnableServerStreamingOut 0" })
			UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), Cmd, nullptr);

		auto World = (UObject*)GetWorld();
		static int PersistentLevelOffset = World->GetOffset("PersistentLevel", false);
		auto Level = PersistentLevelOffset != -1 ? World->Get<UObject*>(PersistentLevelOffset) : nullptr;
		static int WorldSettingsOffset = Level ? Level->GetOffset("WorldSettings", false) : -1;
		auto Settings = Level && WorldSettingsOffset != -1 ? Level->Get<UObject*>(WorldSettingsOffset) : nullptr;
		static int WorldPartitionOffset = Settings ? Settings->GetOffset("WorldPartition", false) : -1;
		auto WP = Settings && WorldPartitionOffset != -1 ? Settings->Get<UObject*>(WorldPartitionOffset) : nullptr;

		if (!WP)
		{
			LOG_WARN(LogDev, "Net26: no world partition found (level {}, settings {}).", Level ? "yes" : "no", Settings ? "yes" : "no");
			return;
		}

		int ModeOffset = WP->GetOffset("ServerStreamingMode", false);
		int OutModeOffset = WP->GetOffset("ServerStreamingOutMode", false);
		int OldMode = ModeOffset != -1 ? WP->Get<uint8>(ModeOffset) : -1;
		int OldOutMode = OutModeOffset != -1 ? WP->Get<uint8>(OutModeOffset) : -1;

		if (ModeOffset != -1)
			WP->Get<uint8>(ModeOffset) = 1; // EWorldPartitionServerStreamingMode::Disabled

		if (OutModeOffset != -1)
			WP->Get<uint8>(OutModeOffset) = 1; // EWorldPartitionServerStreamingOutMode::Disabled

		LOG_INFO(LogDev, "Net26: server streaming off for {} (mode {} -> 1 at 0x{:x}, out mode {} -> 1 at 0x{:x}).",
			WP->GetFullName(), OldMode, ModeOffset, OldOutMode, OutModeOffset);
	}
}
