#pragma once

// 26.x helpers for getting changes on placed level actors (doors, chests, trees) to clients.

#include "reboot.h"
#include "Actor.h"
#include "log.h"
#include "KismetSystemLibrary.h"
#include "UObjectArray.h"
#include "finder.h"
#include "hooking.h"
#include "bytecodedump26.h"
#include <map>
#include <cmath>
#include <set>
#include <format>
#include <algorithm>
#include <vector>
#include <string>

namespace Net26
{
	// 26.30: UEngine::GetGlobalFunctionCallspace. Blueprint calls to static functions marked "authority only" ask this first,
	// and it takes any world with a net driver for a client, so the call is skipped without a word and returns nothing. That
	// is why throws used up the item and spawned no projectile. On our server they run here.
	inline int __fastcall GlobalCallspaceHook(void* Engine, UObject* Function, UObject* Target, void* Stack)
	{
		if (!Function || !(*(uint32*)(__int64(Function) + 0xB0) & 0x4))
			return 2; // FunctionCallspace::Local

		static std::map<UObject*, bool> Allowed;
		auto It = Allowed.find(Function);

		if (It == Allowed.end())
		{
			// Fire, water and electricity (Curie) stay off, as they always were here: the server froze for good in the same
			// second a Molotov first ran ExecuteFireApplication, and the PC ran out of memory 13 seconds later. That function did
			// return, so if the fire is to blame it is what it started.
			auto Name = Function->GetFullName();
			It = Allowed.emplace(Function, !Name.contains("Curie")).first;
			LOG_INFO(LogDev, "Callspace: {} {}.", Name, It->second ? "runs on the server now" : "stays off");
		}

		if (!It->second)
			return 0; // Absorbed

		return 2; // FunctionCallspace::Local
	}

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

	// Fallback for a door whose panel doesn't swing on the server: turn the panel's collision off while it is open, so
	// the server lets the player through. Only components named like a door panel (not the frame or wall).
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

	// An ability system component remembers whether it belongs to a client's copy of its actor, and then ignores every
	// effect, damage included. It works that out when it is registered, so components that came with a streamed-in building
	// (slurp trucks) still hold the answer from before we took authority. Switching replication off and on makes the game
	// work it out again.
	inline bool RefreshAbilityAuthority(AActor* Actor)
	{
		int ComponentOffset = Actor->GetOffset("AbilitySystemComponent", false);
		auto Component = ComponentOffset != -1 ? Actor->Get<UObject*>(ComponentOffset) : nullptr;

		if (!Component)
			return false;

		static int ReplicatesOffset = Component->GetOffset("bReplicates", false);
		static auto SetIsReplicatedFn = FindObject<UFunction>(L"/Script/Engine.ActorComponent.SetIsReplicated");

		if (ReplicatesOffset == -1 || !SetIsReplicatedFn || !Component->ReadBitfieldValue(ReplicatesOffset, GetFieldMask(Component->GetProperty("bReplicates", false))))
			return false; // Not replicated: it never counts as a client's copy.

		uint8 Params[16]{};
		Component->ProcessEvent(SetIsReplicatedFn, Params);
		memset(Params, 0, sizeof(Params));
		Params[0] = 1;
		Component->ProcessEvent(SetIsReplicatedFn, Params);
		return true;
	}

	// Pieces that got their role from TakeEarlyAuthority, before their components were ready for the refresh above.
	inline std::set<AActor*> EarlyAuthority;

	// Geysers, launchers, ziplines and rails: write down their scripts once, to read what they wait for.
	inline void DumpTravelScript(AActor* Actor)
	{
		static std::set<UObject*> Seen;
		auto Class = (UObject*)Actor->ClassPrivate;

		if (!Globals::bLogClientRPCs || !Class || !Seen.insert(Class).second)
			return;

		auto Name = Class->GetName();

		for (auto Part : { "Geyser", "Launcher", "ZipLine", "Zipline", "GrindRail", "BouncePad", "JumpPad", "Launch_Pad", "Vent" })
		{
			if (Name.find(Part) == std::string::npos)
				continue;

			LOG_INFO(LogDev, "Travel: {} ({}) is on the map.", Actor->GetName(), Name);
			BytecodeDump26::DumpClass(Actor);
			return;
		}
	}

	// Replaces a few bytes of the exe's code, if they are what we expect there.
	inline bool PatchCode(uint64 Address, const std::vector<uint8>& Expected, const std::vector<uint8>& New, const char* What)
	{
		if (!Address)
			return false;

		DWORD Old = 0;

		if (memcmp((void*)Address, Expected.data(), Expected.size()) != 0 || !VirtualProtect((void*)Address, New.size(), PAGE_EXECUTE_READWRITE, &Old))
		{
			LOG_WARN(LogDev, "{}: could not change the code.", What);
			return false;
		}

		memcpy((void*)Address, New.data(), New.size());
		VirtualProtect((void*)Address, New.size(), Old, &Old);
		FlushInstructionCache(GetCurrentProcess(), (void*)Address, New.size());
		LOG_INFO(LogDev, "{}: code changed.", What);
		return true;
	}

	// 26.30: ULevel::InitializeNetworkActors, which runs for every piece of map before its actors begin play. It takes a world
	// with a net driver for a client's: it gives every placed actor the client's role, and deletes the ones that only a server
	// has. Geysers, ziplines and the like then never start. One byte decides it: "is a client = 1". Make that 0 on our server.
	// Off with -clientroles.
	inline void KeepServerRoles()
	{
		auto Code = (uint8*)(RvaOnBuild(26.30, 0x381825E) | RvaOnBuild(27.11, 0x169C7C9) | RvaOnBuild(28.00, 0x13C6F19)); // mov byte ptr [rbp+67h], 1
		static const uint8 Expected[] = { 0xC6, 0x45, 0x67, 0x01 };

		uint64 Jump = RvaOnBuild(24.40, 0x14FF7D7) | RvaOnBuild(25.30, 0x10163F3); // je over the client's part: make it always jump

		// 30.00 asks for the world's net mode and keeps the answer: mov r13d, eax (cmp [rdi+0A8h], esi). Make that "standalone": xor r13d, r13d.
		uint64 Answer = RvaOnBuild(30.00, 0x1471FC0);

		if (!Code && !Jump && !Answer)
			return;

		if (std::string(GetCommandLineA()).find("-clientroles") != std::string::npos)
		{
			LOG_INFO(LogDev, "Roles: left as they are (-clientroles).");
			return;
		}

		if (Answer)
		{
			PatchCode(Answer, { 0x44, 0x8B, 0xE8, 0x39, 0xB7 }, { 0x45, 0x33, 0xED, 0x39, 0xB7 }, "Roles");
			return;
		}

		if (Jump)
		{
			PatchCode(Jump, { 0x74, 0x10 }, { 0xEB, 0x10 }, "Roles");
			return;
		}

		DWORD Old = 0;

		if (memcmp(Code, Expected, sizeof(Expected)) != 0 || !VirtualProtect(Code + 3, 1, PAGE_EXECUTE_READWRITE, &Old))
		{
			LOG_WARN(LogDev, "Roles: could not change the code, placed actors come up with the client's role.");
			return;
		}

		Code[3] = 0;
		VirtualProtect(Code + 3, 1, Old, &Old);
		FlushInstructionCache(GetCurrentProcess(), Code + 3, 1);
		LOG_INFO(LogDev, "Roles: placed actors keep the server's role from the start.");
	}

	// The ability component's own note that it's a client's copy (see RefreshAbilityAuthority). On 22.30 switching replication off and on
	// may not renew it: pieces of the map took no damage from any hit, while walls built during the match did (28 December). So
	// take the note away ourselves. Returns true if it was there.
	inline int GetCopyFlagOffset(UObject* Component)
	{
		static int Offset = Component->GetOffset("bCachedIsNetSimulated", false);
		static bool bLogged = false;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "Authority: the ability component's note about being a client's copy is at 0x{:x}.", Offset);
		}

		return Offset;
	}

	inline bool ClearCopyFlag(AActor* Actor)
	{
		static int ComponentOffset = Actor->GetOffset("AbilitySystemComponent", false);
		auto Component = ComponentOffset != -1 ? Actor->Get<UObject*>(ComponentOffset) : nullptr;
		int Offset = Component ? GetCopyFlagOffset(Component) : -1;

		if (Offset == -1)
			return false;

		static auto Mask = GetFieldMask(Component->GetProperty("bCachedIsNetSimulated", false));

		if (!Component->ReadBitfieldValue(Offset, Mask))
			return false;

		Component->SetBitfieldValue(Offset, Mask, false);
		return true;
	}

	// Every placed actor must be ours on the server (Role 3, ROLE_Authority): the game refuses to open doors, and probably
	// to damage buildings, otherwise. Actors streamed in later can come up with the client's roles. Returns true if it
	// had to fix them.
	inline bool EnsureAuthority(AActor* Actor)
	{
		static int RoleOffset = Actor->GetOffset("Role", false);
		static int RemoteRoleOffset = Actor->GetOffset("RemoteRole", false);

		if (RoleOffset == -1 || RemoteRoleOffset == -1)
			return false;

		if (Fortnite_Version >= 26)
			DumpTravelScript(Actor);

		uint8 OldRole = Actor->Get<uint8>(RoleOffset);

		if (OldRole == 3)
		{
			if (!EarlyAuthority.empty() && EarlyAuthority.erase(Actor))
				RefreshAbilityAuthority(Actor);

			return false;
		}

		// Clients get their level actors with the two roles swapped, so swap them back.
		Actor->Get<uint8>(RoleOffset) = 3;
		Actor->Get<uint8>(RemoteRoleOffset) = OldRole;

		static int Logged = 0;

		if (HasServerFixes() && RefreshAbilityAuthority(Actor) && Logged++ < 30)
			LOG_INFO(LogDev, "Authority: refreshed the ability component of {}.", Actor->GetName());

		return true;
	}

	// The same for a piece that is still being set up. EnsureAuthority finishes the job on its next sweep.
	inline bool TakeEarlyAuthority(AActor* Actor)
	{
		static int RoleOffset = Actor->GetOffset("Role", false);
		static int RemoteRoleOffset = Actor->GetOffset("RemoteRole", false);

		if (RoleOffset == -1 || RemoteRoleOffset == -1 || Actor->Get<uint8>(RoleOffset) == 3)
			return false;

		Actor->Get<uint8>(RemoteRoleOffset) = Actor->Get<uint8>(RoleOffset);
		Actor->Get<uint8>(RoleOffset) = 3;
		EarlyAuthority.insert(Actor);
		return true;
	}

	// Buildings that were hit but got no damage: the game gives up silently, so say what it could have been.
	struct FHit { AActor* Building; int32 Index; ULONGLONG Time; };
	inline std::vector<FHit> Hits;
	inline std::map<AActor*, ULONGLONG> LastDamaged;

	inline void OnBuildingDamaged(AActor* Building)
	{
		if (LastDamaged.size() > 2000)
			LastDamaged.clear();

		if (Building)
			LastDamaged[Building] = GetTickCount64();
	}

	inline void WatchHit(AActor* Building)
	{
		for (auto& Hit : Hits)
		{
			if (Hit.Building == Building)
				return;
		}

		if (Hits.size() < 100)
			Hits.push_back({ Building, Building->InternalIndex, GetTickCount64() });
	}

	inline void TickHits()
	{
		static int Logged = 0;
		static std::set<AActor*> Refreshed;
		auto Time = GetTickCount64();

		for (size_t i = 0; i < Hits.size();)
		{
			auto Hit = Hits[i];

			if (Time < Hit.Time + 500)
			{
				++i;
				continue;
			}

			Hits.erase(Hits.begin() + i);

			auto Item = GetItemByIndex(Hit.Index);
			auto Damaged = LastDamaged.find(Hit.Building);

			if (!Item || Item->Object != Hit.Building || Hit.Building->IsActorBeingDestroyed() || (Damaged != LastDamaged.end() && Damaged->second + 500 >= Hit.Time))
				continue;

			bool bWasCopy = Fortnite_Version < 24 && ClearCopyFlag(Hit.Building);
			bool bRefreshed = Refreshed.insert(Hit.Building).second && RefreshAbilityAuthority(Hit.Building);

			if (Logged++ >= 40)
				continue;

			auto Building = Hit.Building;
			int ComponentOffset = Building->GetOffset("AbilitySystemComponent", false), AttributesOffset = Building->GetOffset("BuildingAttributeSet", false);
			int InvulnerableOffset = Building->GetOffset("bIsInvulnerable", false), TeamOffset = Building->GetOffset("TeamIndex", false);
			constexpr int DamageFunction = 0x9a8 / 8; // 26.30: the virtual that deals damage to a building.

			LOG_WARN(LogDev, "Hit without damage: {} (invulnerable {}, team {}, attributes {}, ability component {}, damage function exe+0x{:x}); ability component refreshed: {}.", Building->GetName(),
				InvulnerableOffset != -1 && Building->ReadBitfieldValue(InvulnerableOffset, GetFieldMask(Building->GetProperty("bIsInvulnerable", false))),
				TeamOffset != -1 ? (int)Building->Get<uint8>(TeamOffset) : -1,
				AttributesOffset != -1 && Building->Get<UObject*>(AttributesOffset) ? "yes" : "none",
				ComponentOffset != -1 && Building->Get<UObject*>(ComponentOffset) ? "yes" : "none",
				Fortnite_Version == 26.30 ? __int64(Building->VFTable[DamageFunction]) - __int64(GetModuleHandleW(0)) : 0, bRefreshed);

			if (auto Component = ComponentOffset != -1 && Fortnite_Version < 24 ? Building->Get<UObject*>(ComponentOffset) : nullptr)
			{
				int OwnerOffset = Component->GetOffset("OwnerActor", false), AvatarOffset = Component->GetOffset("AvatarActor", false), SetsOffset = Component->GetOffset("SpawnedAttributes", false);
				auto Owner = OwnerOffset != -1 ? Component->Get<UObject*>(OwnerOffset) : nullptr, Avatar = AvatarOffset != -1 ? Component->Get<UObject*>(AvatarOffset) : nullptr;
				LOG_WARN(LogDev, "Hit without damage: its component counted as a client's copy: {}; owner {}, avatar {}, {} attribute sets.", bWasCopy, Owner ? Owner->GetName() : "none", Avatar ? Avatar->GetName() : "none",
					SetsOffset != -1 ? Component->Get<TArray<UObject*>>(SetsOffset).Num() : -1);
			}
		}
	}

	// The game's own server open/close for a building wall's door (26.30). It checks authority and the door component,
	// fills in who opened it, and sets the pose the wall's tick swings the panel to. Style 3 closes, 2 is the game's
	// "something hit the door", anything else opens.
	// Instigator is an actor's address, except on 30.00: there it is a weak pointer (object index and serial number) in the same register.
	using UseDoorFn = void(__fastcall*)(AActor* Wall, uint8 Style, uint64 Instigator);

	inline bool IsDoorInstigatorWeak()
	{
		static bool bWeak = RvaOnBuild(30.00, 1) != 0;
		return bWeak;
	}

	inline AActor* ReadDoorInstigator(uint64 Instigator)
	{
		if (!IsDoorInstigatorWeak())
			return (AActor*)Instigator;

		int Index = (int)(uint32)Instigator, Serial = (int)(uint32)(Instigator >> 32);
		auto Item = Serial && Index >= 0 ? GetItemByIndex(Index) : nullptr;
		return Item && Item->SerialNumber == Serial ? (AActor*)Item->Object : nullptr;
	}

	inline uint64 MakeDoorInstigator(AActor* Instigator)
	{
		if (!Instigator || !IsDoorInstigatorWeak())
			return (uint64)Instigator;

		// No serial number means nothing has a weak pointer to it yet. The door then opens for nobody.
		auto Item = GetItemByIndex(Instigator->InternalIndex);
		return Item && Item->Object == Instigator && Item->SerialNumber ? ((uint64)(uint32)Item->SerialNumber << 32) | (uint32)Instigator->InternalIndex : 0;
	}

	inline uint64 GetUseDoor()
	{
		return RvaOnBuild(26.30, 0x7CE1164) | RvaOnBuild(25.30, 0x9165244) | RvaOnBuild(27.11, 0x94B77C4) | RvaOnBuild(28.00, 0x8912AA4) | RvaOnBuild(30.00, 0x93ECB58) | RvaOnBuild(22.30, 0x7C98548) | RvaOnBuild(22.40, 0x79D7530);
	}

	// All but 26.30: the server also opens a door by itself when somebody walks into it, and never told the players, since a placed wall
	// sleeps until it is woken. Their own game kept it closed, and the server's corrections pulled them through (the 04:40 match
	// on 27 December, 39 doors).
	inline UseDoorFn UseDoorOriginal = nullptr;
	inline bool bWeUseDoor = false; // SetDoorOpen wakes the door by itself

	inline void __fastcall UseDoorHook(AActor* Wall, uint8 Style, uint64 Instigator)
	{
		static int Offset = Wall->GetOffset("bDoorOpen", false);
		static auto Mask = Offset != -1 ? GetFieldMask(Wall->GetProperty("bDoorOpen", false)) : 0;
		bool bBefore = Offset != -1 && Wall->ReadBitfieldValue(Offset, Mask);
		UseDoorOriginal(Wall, Style, Instigator);

		if (bWeUseDoor || Offset == -1 || Wall->ReadBitfieldValue(Offset, Mask) == bBefore)
			return;

		WakeForReplication(Wall, "door used by the game");
		static FLogBudget Budget{ 60 };

		if (Budget.Take())
		{
			auto Opener = ReadDoorInstigator(Instigator);
			LOG_INFO(LogInteraction, "Door {}: the game {} it (style {}) for {}.", Wall->GetName(), bBefore ? "closed" : "opened", Style, Opener ? Opener->GetName() : "nobody");
		}
	}

	inline void InstallDoors()
	{
		if (auto Address = RvaOnBuild(26.30, 1) ? 0 : GetUseDoor())
			Hooking::MinHook::Hook((PVOID)Address, (PVOID)UseDoorHook, (PVOID*)&UseDoorOriginal, "UseDoor");
	}

	// SEH-guarded. Nothing with a destructor may live in this frame.
	inline bool TryUseDoor(UseDoorFn Fn, AActor* Wall, uint8 Style, uint64 Instigator)
	{
		__try
		{
			Fn(Wall, Style, Instigator);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// The wall's own Tick, which swings the panel. Used when the engine isn't ticking the wall on the server.
	using WallTickFn = void(__fastcall*)(AActor* Wall, float DeltaSeconds);

	inline bool TryTickWall(WallTickFn Fn, AActor* Wall, float DeltaSeconds)
	{
		__try
		{
			Fn(Wall, DeltaSeconds);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	struct FDoorPose
	{
		double V[6] = {}; // RelativeLocation, RelativeRotation (doubles on UE5)
	};

	inline FDoorPose GetDoorPose(UObject* DoorComponent)
	{
		FDoorPose Pose;
		static int LocationOffset = DoorComponent->GetOffset("RelativeLocation", false);
		static int RotationOffset = DoorComponent->GetOffset("RelativeRotation", false);

		if (LocationOffset != -1)
			memcpy(Pose.V, (uint8*)DoorComponent + LocationOffset, 3 * sizeof(double));

		if (RotationOffset != -1)
			memcpy(Pose.V + 3, (uint8*)DoorComponent + RotationOffset, 3 * sizeof(double));

		return Pose;
	}

	inline double PoseChange(const FDoorPose& A, const FDoorPose& B)
	{
		double Change = 0;

		for (int k = 0; k < 6; ++k)
			Change += std::abs(A.V[k] - B.V[k]);

		return Change;
	}

	inline UObject* GetDoorComponent(AActor* Door)
	{
		for (auto Name : { "DoorComponent", "SlidingDoorComponent", "DoubleDoorComponent" })
		{
			int Offset = Door->GetOffset(Name, false);

			if (auto Component = Offset != -1 ? Door->Get<UObject*>(Offset) : nullptr)
				return Component;
		}

		return nullptr;
	}

	// Some solid walls have a door component too, with nothing in it. "Opening" those lets everyone walk and shoot through.
	inline bool IsRealDoor(AActor* Wall)
	{
		auto Component = Wall ? GetDoorComponent(Wall) : nullptr;

		if (!Component || Wall->GetName().find("Solid") != std::string::npos)
			return false;

		bool bKnown = false;

		for (auto Name : { "SkeletalMesh", "SkeletalMeshAsset", "SkinnedAsset", "StaticMesh" })
		{
			int Offset = Component->GetOffset(Name, false);

			if (Offset == -1)
				continue;

			bKnown = true;

			if (Component->Get<UObject*>(Offset))
				return true;
		}

		return !bKnown;
	}

	struct FPendingDoor
	{
		AActor* Door;
		int32 Index;
		FDoorPose Before;
		ULONGLONG Started;
		ULONGLONG LastTick;
		bool bOpen;
		bool bDriven = false; // we tick the wall ourselves
	};

	inline std::vector<FPendingDoor> PendingDoors;

	// Watches doors that were just used. If the panel hasn't moved after 0.3 s the engine isn't ticking the wall, so tick
	// it here until it settles. If that fails too, fall back to the collision switch.
	inline void TickDoors()
	{
		static auto WallTick = (WallTickFn)(RvaOnBuild(26.30, 0x155EFD4) | RvaOnBuild(25.30, 0x1017898) | RvaOnBuild(27.11, 0x127B590) | RvaOnBuild(28.00, 0x11E6C38) | RvaOnBuild(30.00, 0x1A91968));
		auto NowMs = GetTickCount64();

		for (size_t i = 0; i < PendingDoors.size();)
		{
			auto& Pending = PendingDoors[i];
			// Streamed out or destroyed doors are dropped without touching them.
			auto Component = GetObjectByIndex(Pending.Index) == Pending.Door ? GetDoorComponent(Pending.Door) : nullptr;

			if (!Component)
			{
				PendingDoors.erase(PendingDoors.begin() + i);
				continue;
			}

			if (NowMs - Pending.Started < 2000)
			{
				if (!Pending.bDriven && NowMs - Pending.Started >= 300 && PoseChange(GetDoorPose(Component), Pending.Before) <= 1.0)
				{
					Pending.bDriven = true;
					Pending.LastTick = NowMs;
				}
				else if (Pending.bDriven && WallTick && NowMs > Pending.LastTick)
				{
					if (!TryTickWall(WallTick, Pending.Door, (float)(NowMs - Pending.LastTick) / 1000.f))
					{
						LOG_WARN(LogInteraction, "Door {}: ticking the wall crashed.", Pending.Door->GetName());
						WallTick = nullptr;
					}

					Pending.LastTick = NowMs;
				}

				++i;
				continue;
			}

			auto Done = Pending;
			PendingDoors.erase(PendingDoors.begin() + i);

			auto After = GetDoorPose(Component);
			double Change = PoseChange(After, Done.Before);
			bool bMoved = Change > 1.0;
			LOG_INFO(LogInteraction, "Door {} {}: panel {} on the server ({}), yaw {:.0f} -> {:.0f}, total change {:.1f}.", Done.Door->GetName(),
				Done.bOpen ? "open" : "closed", bMoved ? "moved" : "did NOT move", Done.bDriven ? "ticked by us" : "ticked by the engine",
				Done.Before.V[4], After.V[4], Change);

			// Closing always goes through here too, to give back collision a failed open took away.
			if (!bMoved || !Done.bOpen)
				ApplyDoorCollision(Done.Door, Done.bOpen && !bMoved);
		}
	}

	// Doors on 26.x. NewState -1 toggles. Returns false if the actor isn't a door.
	inline bool SetDoorOpen(AActor* Door, int NewState, const char* Why, AActor* Instigator)
	{
		int DoorOpenOffset = Door ? Door->GetOffset("bDoorOpen", false) : -1;

		if (DoorOpenOffset == -1)
			return false;

		// Every wall, floor and roof piece on 26.30 has bDoorOpen; only real doors have a door component.
		if (HasServerFixes() && !GetDoorComponent(Door))
			return false;

		// One E press reached the server twice, and sprinting re-opened a door just closed: ignore toggles of the
		// same door within 0.6 s, and sprint bashes within 2 s of the last change.
		static std::map<AActor*, ULONGLONG> LastChange;
		auto NowMs = GetTickCount64();
		auto It = LastChange.find(Door);
		bool bBash = std::string(Why) == "sprint bash";

		if (It != LastChange.end() && NowMs - It->second < (NewState == 1 && bBash ? 2000ull : 600ull))
			return true;

		auto Mask = GetFieldMask(Door->GetProperty("bDoorOpen", false));
		bool bWasOpen = Door->ReadBitfieldValue(DoorOpenOffset, Mask);
		bool bOpen = NewState == -1 ? !bWasOpen : NewState == 1;

		if (bOpen == bWasOpen)
			return true;

		LastChange[Door] = NowMs;

		static auto UseDoor = (UseDoorFn)GetUseDoor();
		auto Component = GetDoorComponent(Door);
		bool bNative = false;

		if (UseDoor && Component)
		{
			auto Before = GetDoorPose(Component);

			// The wall's tick is what swings the panel.
			struct { bool bEnabled; } TickParams{ true };
			static auto SetActorTickEnabledFn = FindObject<UFunction>(L"/Script/Engine.Actor.SetActorTickEnabled");

			if (SetActorTickEnabledFn)
				Door->ProcessEvent(SetActorTickEnabledFn, &TickParams);

			// What the game's function checks first: Role 3 at 0x14c, and that bDoorOpen (0x20) and bLocalDoorOpen (0x40), which are
			// in one byte (0xd1a on 26.30, 0xd3a on 25.30, 0xd22 on 27.11, 0x1006 on 22.30, 0x1016 on 22.40), both say the opposite of what we ask. We used to write only 0x20.
			auto Raw = (uint8*)Door;
			auto& Bits = Raw[DoorOpenOffset];
			uint8 OldRole = Raw[0x14c], OldBits = Bits;
			EnsureAuthority(Door);
			Bits = bWasOpen ? (Bits | 0x60) : (Bits & ~0x60);

			// The angle a normal door opens to. The game only flips its sign, so it must not be zero.
			auto Angle = (float*)(Raw + DoorOpenOffset - 0x1a);

			if (bOpen && !(Bits & 0x3) && Angle[0] == 0.f && Angle[1] == 0.f && Angle[2] == 0.f)
				Angle[1] = 90.f;

			LOG_INFO(LogInteraction, "Door {} before: role {}, bits {:02x} -> {:02x}, angle {:.0f} {:.0f} {:.0f}.", Door->GetName(), OldRole, OldBits, (uint8)Bits, Angle[0], Angle[1], Angle[2]);

			uint8 Style = !bOpen ? 3 : bBash ? 2 : 0;
			bWeUseDoor = true;
			bNative = TryUseDoor(UseDoor, Door, Style, MakeDoorInstigator(Instigator));
			bWeUseDoor = false;

			int StyleOffset = Door->GetOffset("DoorOpenStyle", false);
			LOG_INFO(LogInteraction, "Door {}: game's own {} (style {}) {}, bDoorOpen now {}, style now {}.", Door->GetName(), bOpen ? "open" : "close", Style,
				bNative ? "ran" : "crashed", Door->ReadBitfieldValue(DoorOpenOffset, Mask), StyleOffset != -1 ? (int)Door->Get<uint8>(StyleOffset) : -1);

			bNative = bNative && Door->ReadBitfieldValue(DoorOpenOffset, Mask) == bOpen; // else it refused

			if (bNative)
			{
				std::erase_if(PendingDoors, [&](const FPendingDoor& Other) { return Other.Door == Door; });
				PendingDoors.push_back({ Door, Door->InternalIndex, Before, NowMs, NowMs, bOpen });
			}
		}

		// bDoorOpen is what replicates, so make sure it changed.
		if (Door->ReadBitfieldValue(DoorOpenOffset, Mask) != bOpen)
		{
			Door->SetBitfieldValue(DoorOpenOffset, Mask, bOpen);

			if (GetUseDoor()) // bLocalDoorOpen too, or the game refuses the next change
				((uint8*)Door)[DoorOpenOffset] = bOpen ? (((uint8*)Door)[DoorOpenOffset] | 0x40) : (((uint8*)Door)[DoorOpenOffset] & ~0x40);

			if (auto OnRepFn = bNative ? nullptr : Door->FindFunction("OnRep_bDoorOpen"))
				Door->ProcessEvent(OnRepFn);
		}

		if (!bNative)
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
