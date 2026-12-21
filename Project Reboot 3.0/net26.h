#pragma once

// 26.x helpers for getting changes on placed level actors (doors, chests, trees) to clients.

#include "reboot.h"
#include "Actor.h"
#include "log.h"
#include "KismetSystemLibrary.h"
#include <map>
#include <set>
#include <format>
#include <algorithm>
#include <vector>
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

	// The door's components, via the engine's K2_GetComponentsByClass(ActorComponent).
	inline std::vector<UObject*> GetComponents(AActor* Actor)
	{
		std::vector<UObject*> Result;
		static auto Fn = FindObject<UFunction>(L"/Script/Engine.Actor.K2_GetComponentsByClass");
		static auto ActorComponentClass = FindObject<UClass>(L"/Script/Engine.ActorComponent");

		if (!Fn || !ActorComponentClass || !Actor)
			return Result;

		struct { UClass* ComponentClass; TArray<UObject*> ReturnValue; } Params{ ActorComponentClass };
		Actor->ProcessEvent(Fn, &Params);

		for (int i = 0; i < Params.ReturnValue.Num(); ++i)
		{
			if (auto Component = Params.ReturnValue.at(i))
				Result.push_back(Component);
		}

		return Result;
	}

	// A door that opens on the client but still blocks: the server never moved its door. On the server:
	// - skeletal door meshes only animate when rendered, so make them always tick (like pawns);
	// - the door panel's collision is turned off while open and restored when closed, so the server lets the player
	//   through whatever the panel's pose is. Only components named like a door panel (not the frame or wall).
	// Logs a class's own properties (name @ offset) and functions, up to UObject, once per class. Used to find the
	// replicated door state and the sprint-bash/sound functions on 26.30.
	inline void DumpClassLayout(UObject* Obj, const char* Why)
	{
		static std::set<UObject*> Dumped;

		if (!Obj || Fortnite_Version < 12.10)
			return;

		for (UStruct* Cls = Obj->ClassPrivate; Cls; Cls = Cls->GetSuperStruct())
		{
			if (Dumped.count((UObject*)Cls))
				break;

			Dumped.insert((UObject*)Cls);
			std::string ClassName = ((UObject*)Cls)->GetName();

			if (ClassName == "Actor" || ClassName == "ActorComponent" || ClassName == "Object")
				break;

			std::string Props, Funcs;

			for (void* Prop = *(void**)(__int64(Cls) + Offsets::Children); Prop; Prop = GetNext(Prop))
				Props += GetFNameOfProp(Prop)->ToString() + "@0x" + std::format("{:x}", *(int*)(__int64(Prop) + Offsets::Offset_Internal)) + " ";

			// UStruct::Children (UField*, the functions) sits just before ChildProperties; UField::Next follows UObject.
			int Guard = 0;

			for (auto Fn = *(UObject**)(__int64(Cls) + Offsets::Children - 8); Fn && Guard < 400; Fn = *(UObject**)(__int64(Fn) + 0x28), ++Guard)
				Funcs += Fn->GetName() + " ";

			LOG_INFO(LogDev, "Layout ({}) {} props: {}", Why, ClassName, Props);
			LOG_INFO(LogDev, "Layout ({}) {} funcs: {}", Why, ClassName, Funcs);
		}
	}

	inline void ApplyDoorCollision(AActor* Door, bool bOpen)
	{
		static auto SkeletalClass = FindObject<UClass>(L"/Script/Engine.SkeletalMeshComponent");
		static auto PrimitiveClass = FindObject<UClass>(L"/Script/Engine.PrimitiveComponent");
		static auto SetCollisionFn = FindObject<UFunction>(L"/Script/Engine.PrimitiveComponent.SetCollisionEnabled");
		static auto GetCollisionFn = FindObject<UFunction>(L"/Script/Engine.PrimitiveComponent.GetCollisionEnabled");
		static std::map<UObject*, uint8> SavedCollision;
		static int Logged = 0;

		auto Components = GetComponents(Door);
		std::string Names;

		for (auto Component : Components)
		{
			auto Name = Component->GetName();
			auto ClassName = Component->ClassPrivate ? ((UObject*)Component->ClassPrivate)->GetName() : "?";
			Names += Name + " (" + ClassName + "), ";

			if (SkeletalClass && Component->IsA(SkeletalClass))
			{
				static int TickOptionOffset = Component->GetOffset("VisibilityBasedAnimTickOption", false);

				if (TickOptionOffset != -1)
					Component->Get<uint8>(TickOptionOffset) = 0; // AlwaysTickPoseAndRefreshBones
			}

			if (!PrimitiveClass || !Component->IsA(PrimitiveClass) || !SetCollisionFn)
				continue;

			std::string Lower = Name;
			std::transform(Lower.begin(), Lower.end(), Lower.begin(), ::tolower);

			if (Lower.find("door") == std::string::npos || Lower.find("frame") != std::string::npos || Lower.find("wall") != std::string::npos)
				continue;

			if (bOpen)
			{
				uint8 Current = 3;

				if (GetCollisionFn)
					Component->ProcessEvent(GetCollisionFn, &Current);

				if (!SavedCollision.count(Component))
					SavedCollision[Component] = Current;

				uint8 None = 0; // ECollisionEnabled::NoCollision
				Component->ProcessEvent(SetCollisionFn, &None);
			}
			else if (SavedCollision.count(Component))
			{
				uint8 Restore = SavedCollision[Component];
				SavedCollision.erase(Component);
				Component->ProcessEvent(SetCollisionFn, &Restore);
			}
		}

		if (Logged++ < 10)
			LOG_INFO(LogInteraction, "Door {} components: {}", Door->GetName(), Names.empty() ? "none" : Names);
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

		DumpClassLayout(Door, Why);

		for (auto Component : GetComponents(Door))
			DumpClassLayout(Component, Why);

		ApplyDoorCollision(Door, bOpen);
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
