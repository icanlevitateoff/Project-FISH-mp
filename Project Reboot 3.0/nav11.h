#pragma once

// 11.50: a map of walkable ground (navmesh) for the game's own bots (gamebots11.h). They pick targets but never take a step.
//
// The game files hold a finished navmesh of the island for these bots (Apollo_Nav_Gameplay, agent "Phoebe"), but its class refuses
// to exist on a client build. So before the map loads the class is allowed to. Seen on 27 December, 23:33: all 95 bots stood on it.
//
// If the map comes without a navigation system or navmesh after all, we ask the game's own function for a new one
// (AddNavigationSystemToWorld), built at runtime and only around bots, because the whole island would be too much.
//
// Everything is logged ("Nav11:"), and two bots are pushed once, to see which part of walking doesn't work. -nobotnav turns it off.

#include "reboot.h"
#include "Actor.h"
#include "fishbots.h"
#include "LevelStreamingDynamic.h"
#include "oldbuilds.h"
#include "watchdog26.h"
#include <format>
#include <map>
#include <string>
#include <vector>

namespace Nav11
{
	inline bool bPrepared = false;
	inline bool bAroundBots = false; // Our own navmesh, built around bots. The game's finished one must not be touched.

	struct FPushed
	{
		AController* Controller = nullptr;
		int Index = -1;
		FVector From;
		float Start = 0.f;
		bool bInput = false; // Pushed by hand each tick, instead of sent somewhere by the game's path following.
	};

	struct FBox { AActor* Actor = nullptr; int Index = -1; float LastUsed = 0.f; };

	struct FState
	{
		bool bChecked = false, bRemade = false, bAskedForMap = false;
		bool bBlind = false; // No navmesh, or none where the bots are: they walk in straight lines (walk11.h).
		int SecondsOff = 0; // How long no bot has stood on the navmesh.
		float GiveUpTime = -1.f; // Until then we wait for the game's own navmesh.
		int StatusLogs = 0, Registered = 0, PushRounds = 0;
		float ReadyTime = -1.f, NextStatus = 0.f;
		std::map<AActor*, int> Invokers; // Pawn and its object index.
		std::map<std::pair<int, int>, FBox> Boxes; // by square of the map
		int BoxesMade = 0, BoxesRemoved = 0;
		bool bNoBoxes = false;
		std::vector<FPushed> Pushed;
		std::map<AActor*, int> WithoutTree; // Bots whose tree the game refused to start, and their object index.
	};

	inline FState State;

	inline const char* SystemClasses[] = { "NavigationSystemV1", "FortNavSystem", "AthenaNavSystem" };

	inline UObject* ReadObject(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		return Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
	}

	// Henchmen and bosses (guards12.h), by controller and by body, with their object index. They walk and fight, but aren't part of the match.
	inline std::map<UObject*, int> Guards;

	inline bool IsGuard(AActor* Controller)
	{
		auto Is = [](UObject* Object) { auto Known = Object ? Guards.find(Object) : Guards.end(); return Known != Guards.end() && Known->second == Object->InternalIndex; };
		return !Guards.empty() && Controller && (Is(Controller) || Is(((AController*)Controller)->GetPawn()));
	}

	// Ours to move: a bot with a running tree, or one whose tree was refused. The others (henchmen, bots still being made) aren't ready.
	inline bool IsReady(AActor* Controller)
	{
		if (ReadObject(Controller, "BrainComponent"))
			return true;

		auto Known = State.WithoutTree.find(Controller);
		return Known != State.WithoutTree.end() && Known->second == Controller->InternalIndex;
	}

	inline std::string Describe(UObject* Object) { return Object ? Object->GetName() : "none"; }

	inline std::string ReadBit(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		return Offset == -1 ? "?" : Object->ReadBitfieldValue(Offset, GetFieldMask(Object->GetProperty(Field, false))) ? "1" : "0";
	}

	inline bool ReturnsFalse(void* Function)
	{
		auto Code = (uint8*)Function;
		return Code && (Code[0] == 0x32 || Code[0] == 0x30 || Code[0] == 0x33 || Code[0] == 0x31) && Code[1] == 0xC0 && Code[2] == 0xC3;
	}

	// NeedsLoadForClient's place in the function table isn't known on this build, but the class overrides it with a function that only
	// returns false, and the overridable functions of UObject come first.
	inline bool AllowOnClient(UObject* NavMesh, UObject* Actor)
	{
		constexpr int First = 8, Last = 60;
		std::vector<int> Found;
		std::string Text;

		for (int i = First; i < Last; ++i)
		{
			if (NavMesh->VFTable[i] == Actor->VFTable[i])
				continue;

			auto Code = (uint8*)NavMesh->VFTable[i];
			Text += std::format(" {}:{:02x}{:02x}{:02x}", i, (int)Code[0], (int)Code[1], (int)Code[2]);

			if (ReturnsFalse(Code) && !ReturnsFalse(Actor->VFTable[i]))
				Found.push_back(i);
		}

		LOG_INFO(LogAI, "Nav11: functions AthenaNavMesh replaces:{}", Text);

		if (Found.size() != 1)
		{
			LOG_WARN(LogAI, "Nav11: {} of them only return false, so the client check isn't clear; left alone.", Found.size());
			return false;
		}

		auto& Entry = NavMesh->VFTable[Found[0]];
		DWORD OldProtection = 0, Unused = 0;

		if (!VirtualProtect(&Entry, sizeof(void*), PAGE_READWRITE, &OldProtection))
		{
			LOG_WARN(LogAI, "Nav11: could not change AthenaNavMesh's function table.");
			return false;
		}

		Entry = Actor->VFTable[Found[0]];
		VirtualProtect(&Entry, sizeof(void*), OldProtection, &Unused);
		LOG_INFO(LogAI, "Nav11: the navmesh may exist on a client build now (function {}).", Found[0]);
		return true;
	}

	inline void SetOnAllSystems(const char* Name, bool Value)
	{
		for (auto Class : SystemClasses)
			AI26::SetBit(AI26::FindDefault(Class), Name, Value);
	}

	// Before the match map opens.
	inline void Prepare()
	{
		if (bPrepared || AI26::HasFlag("-nobotnav"))
			return;

		AI26::StartGuard(); // The start after a crashed one runs without all this.

		if (AI26::bSkipThisRun)
			return;

		auto NavMesh = AI26::FindDefault("AthenaNavMesh"), Actor = AI26::FindDefault("Actor");
		int Generation = NavMesh ? NavMesh->GetOffset("RuntimeGeneration", false) : -1;

		if (!NavMesh || !Actor || Generation == -1)
		{
			LOG_WARN(LogAI, "Nav11: no AthenaNavMesh class, or it can't be built at runtime.");
			return;
		}

		auto Engine = GetEngine();
		int ClassOffset = Engine ? Engine->GetOffset("NavigationSystemClass", false) : -1;
		auto SystemClass = ClassOffset != -1 ? Engine->Get<UClass*>(ClassOffset) : nullptr;

		SetOnAllSystems("bAllowClientSideNavigation", true);

		// Without the world's AI system no blackboard can be set up, and a tree doesn't start without one. The engine can skip it on clients.
		std::string AISystems;

		for (auto Path : { "/Script/Engine.Default__AISystemBase", "/Script/AIModule.Default__AISystem", "/Script/FortniteGame.Default__FortAISystem", "/Script/FortniteGame.Default__AthenaAISystem", "/Script/FortniteAI.Default__AthenaAISystem" })
		{
			if (AI26::SetBit(FindObject<UObject>(std::string(Path)), "bInstantiateAISystemOnClient", true))
				AISystems += std::string(" ") + Path;
		}

		LOG_INFO(LogAI, "Nav11: AI system allowed on a client build for:{}", AISystems.empty() ? " none" : AISystems);

		for (auto Class : { "NavigationSystemModuleConfig", "FortNavSystemConfig", "AthenaNavSystemConfig" })
			AI26::SetBit(AI26::FindDefault(Class), "bCreateOnClient", true);

		LOG_INFO(LogAI, "Nav11: engine's navigation system class {}, the navmesh's building mode is {}.", Describe(SystemClass), (int)NavMesh->Get<uint8>(Generation));
		AllowOnClient(NavMesh, Actor);
		bPrepared = true;
	}

	inline UObject* GetSystem() { return ReadObject(GetWorld(), "NavigationSystem"); }

	inline std::vector<AActor*> FindActors(const wchar_t* ClassPath)
	{
		std::vector<AActor*> Found;

		if (auto Class = FindObject<UClass>(ClassPath))
		{
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < All.Num(); ++i)
				Found.push_back(All.at(i));

			All.Free();
		}

		return Found;
	}

	inline std::vector<AActor*> FindNavMeshes() { return FindActors(L"/Script/NavigationSystem.NavigationData"); }

	// Without the empty stand-in ("AbstractNavData") that a navigation system makes when it has nothing else (12.61, 28 December).
	inline bool HasRealNavMesh() { return !FindActors(L"/Script/NavigationSystem.RecastNavMesh").empty(); }

	inline void LogStatus(const char* When)
	{
		static int ConfigOffset = FindOffsetStruct("/Script/NavigationSystem.NavigationData", "NavDataConfig", false);
		static int NameOffset = FindOffsetStruct("/Script/Engine.NavDataConfig", "Name", false);
		static auto ConfigStruct = FindObject<UStruct>(L"/Script/Engine.NavDataConfig");

		auto System = GetSystem();
		auto Settings = ReadObject(ReadObject(GetWorld(), "PersistentLevel"), "WorldSettings");
		std::string Text;

		for (auto Mesh : FindNavMeshes())
		{
			int Generation = Mesh->GetOffset("RuntimeGeneration", false);
			Text += std::format(" [{} agent {}, building mode {}]", Mesh->GetPathName(), ConfigOffset != -1 && NameOffset != -1 ? Mesh->Get<FName>(ConfigOffset + NameOffset).ToString() : "?",
				Generation != -1 ? (int)Mesh->Get<uint8>(Generation) : -1);
		}

		int AgentsOffset = System ? System->GetOffset("SupportedAgents", false) : -1;

		if (AgentsOffset != -1 && NameOffset != -1 && ConfigStruct)
		{
			auto& Agents = System->Get<TArray<uint8>>(AgentsOffset); // Only its start and length are used.
			Text += " agents:";

			for (int i = 0; i < Agents.Num() && i < 20; ++i)
				Text += " " + ((FName*)((uint8*)Agents.Data + i * ConfigStruct->GetPropertiesSize() + NameOffset))->ToString();
		}

		LOG_INFO(LogAI, "Nav11: {}: system {} (only around bots {}, whole world {}, creates navmeshes {}, building locked {}), main navmesh {}, {} bounds, map's config {} / override {}, {} MB.{}", When,
			System ? System->GetFullName() : "none", ReadBit(System, "bGenerateNavigationOnlyAroundNavigationInvokers"), ReadBit(System, "bWholeWorldNavigable"), ReadBit(System, "bAutoCreateNavigationData"),
			ReadBit(System, "bInitialBuildingLocked"), Describe(ReadObject(System, "MainNavData")), FindActors(L"/Script/NavigationSystem.NavMeshBoundsVolume").size(),
			Describe(ReadObject(Settings, "NavigationSystemConfig")), Describe(ReadObject(Settings, "NavigationSystemConfigOverride")), Watchdog26::GetMemory() / (1024 * 1024), Text);
	}

	// The game's own way to give a world a navigation system, with the map's settings, or default ones if it has none.
	inline void Remake()
	{
		static auto Add = (UObject* (*)(UWorld*, uint8 RunMode, UObject* Config, bool bInitialize, bool bReplace))Addresses::AddNavigationSystemToWorld;
		auto Settings = ReadObject(ReadObject(GetWorld(), "PersistentLevel"), "WorldSettings");

		if (!Add || !Settings)
		{
			LOG_WARN(LogAI, "Nav11: can't make a navigation system (function {}, world settings {}).", Add != nullptr, Settings != nullptr);
			return;
		}

		// Without this limit the whole island would be built.
		if (!AI26::SetBit(AI26::FindDefault("AthenaNavSystem"), "bGenerateNavigationOnlyAroundNavigationInvokers", true))
		{
			LOG_WARN(LogAI, "Nav11: can't limit building to the area around bots, so nothing is built.");
			return;
		}

		bAroundBots = true;
		SetOnAllSystems("bGenerateNavigationOnlyAroundNavigationInvokers", true);
		SetOnAllSystems("bAutoCreateNavigationData", true);
		SetOnAllSystems("bInitialBuildingLocked", false);

		for (auto Class : { "NavigationSystemModuleConfig", "FortNavSystemConfig", "AthenaNavSystemConfig" })
		{
			AI26::SetBit(AI26::FindDefault(Class), "bUseNavigationInvokers", true);
			AI26::SetBit(AI26::FindDefault(Class), "bAutoSpawnMissingNavData", true);
		}

		if (auto NavMesh = AI26::FindDefault("AthenaNavMesh"))
			NavMesh->Get<uint8>(NavMesh->GetOffset("RuntimeGeneration", false)) = 2; // ERuntimeGenerationType::Dynamic

		// A navmesh covers the bounds in the map. Without any, take the whole map; it's still only built around bots.
		if (FindActors(L"/Script/NavigationSystem.NavMeshBoundsVolume").empty())
			SetOnAllSystems("bWholeWorldNavigable", true);

		UObject* Config = nullptr;

		if (!ReadObject(Settings, "NavigationSystemConfig") && !ReadObject(Settings, "NavigationSystemConfigOverride"))
		{
			if (auto Class = FindObject<UClass>(L"/Script/FortniteGame.AthenaNavSystemConfig"))
				Config = UGameplayStatics::SpawnObject(Class, Settings);

			// Kept in the map's settings, or it would be thrown away.
			if (int Offset = Settings->GetOffset("NavigationSystemConfigOverride", false); Config && Offset != -1)
				Settings->Get<UObject*>(Offset) = Config;
		}

		// The map's own settings are objects made earlier, so the changed defaults above don't reach them (12.61).
		for (auto Field : { "NavigationSystemConfig", "NavigationSystemConfigOverride" })
		{
			auto Own = ReadObject(Settings, Field);

			if (!Own)
				continue;

			LOG_INFO(LogAI, "Nav11: {} is a {}: strictly static {}, around bots {}, makes missing navmeshes {}, on clients {}.", Field, Own->ClassPrivate->GetName(), ReadBit(Own, "bStrictlyStatic"), ReadBit(Own, "bUseNavigationInvokers"), ReadBit(Own, "bAutoSpawnMissingNavData"), ReadBit(Own, "bCreateOnClient"));
			AI26::SetBit(Own, "bStrictlyStatic", false);
			AI26::SetBit(Own, "bCreateOnClient", true);
			AI26::SetBit(Own, "bUseNavigationInvokers", true);
			AI26::SetBit(Own, "bAutoSpawnMissingNavData", true);
		}

		LOG_INFO(LogAI, "Nav11: making a new navigation system{}.", Config ? " with our own settings" : "");
		constexpr uint8 GameMode = 1;
		Add(GetWorld(), GameMode, Config, true, true);
	}

	// A navigation system builds nothing outside its bounds. 12.61's map has one volume for them, but no ground was ever built (the first
	// test match, 28 December): it may be meant for others than these bots, or cover the wrong place. So it's opened to everybody, and the
	// system is told that the whole world may be built. That switch isn't in the game's field list on 12.x. The engine keeps it in the
	// one free place between bInitialBuildingLocked (0x40) and bSkipAgentHeightCheckWhenPickingNavData (the next byte's 0x01).
	// Building stays limited to the boxes around bots.
	inline void OpenBounds(const char* When, bool bChange)
	{
		static FishBots::FnCall Bounds("/Script/Engine.Actor.GetActorBounds"), Updated("/Script/NavigationSystem.NavigationSystemV1.OnNavigationBoundsUpdated");
		auto System = GetSystem();

		if (!System || !bAroundBots)
			return;

		int Locked = System->GetOffset("bInitialBuildingLocked", false), Skips = System->GetOffset("bSkipAgentHeightCheckWhenPickingNavData", false), Limit = System->GetOffset("bGenerateNavigationOnlyAroundNavigationInvokers", false);
		int LockedMask = Locked != -1 ? GetFieldMask(System->GetProperty("bInitialBuildingLocked", false)) : 0, SkipsMask = Skips != -1 ? GetFieldMask(System->GetProperty("bSkipAgentHeightCheckWhenPickingNavData", false)) : 0;
		bool bKnown = LockedMask == 0x40 && Skips == Locked + 1 && SkipsMask == 1 && System->GetOffset("bWholeWorldNavigable", false) == -1;
		int Before = Locked != -1 ? System->Get<uint8>(Locked) : -1;

		if (bChange && bKnown)
			System->Get<uint8>(Locked) |= 0x80;

		std::string Text;

		for (auto Volume : FindActors(L"/Script/NavigationSystem.NavMeshBoundsVolume"))
		{
			int Agents = Volume->GetOffset("SupportedAgents", false);

			if (Bounds.IsValid())
				Bounds.Reset().Set("bOnlyCollidingComponents", false).Call(Volume);

			auto Origin = Bounds.Get<FVector>("Origin", FVector()), Extent = Bounds.Get<FVector>("BoxExtent", FVector());
			Text += std::format(" [{}: agents {:x}, middle {:.0f} {:.0f} {:.0f}, half size {:.0f} {:.0f} {:.0f}]", Volume->GetPathName(), Agents != -1 ? Volume->Get<uint32>(Agents) : 0, (double)Origin.X, (double)Origin.Y, (double)Origin.Z,
				(double)Extent.X, (double)Extent.Y, (double)Extent.Z);

			if (!bChange)
				continue;

			if (Agents != -1)
				Volume->Get<uint32>(Agents) |= 0xFFFF; // one bit for each of the 16 possible agents

			if (Updated.IsValid())
				Updated.Reset().Set<AActor*>("NavVolume", Volume).Call(System);
		}

		LOG_INFO(LogAI, "Nav11: bounds {}: switches 0x{:x} (locked at 0x{:x} mask 0x{:x}, height check at 0x{:x} mask 0x{:x}, only around boxes at 0x{:x}), whole world {}, update function {}:{}", When, Before, Locked, LockedMask, Skips, SkipsMask,
			Limit, !bKnown ? "unknown place" : bChange ? "switched on" : Before & 0x80 ? "on" : "off", Updated.IsValid(), Text.empty() ? " no volumes" : Text);
	}

	// What a part of the map brought along, by class.
	inline std::string ListActors(UObject* Level)
	{
		std::map<std::string, int> Kinds;
		std::string Text;

		for (int i = 0; ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = GetObjectByIndex(i);

			if (Object && Object->GetOuter() == Level && Object->ClassPrivate)
				++Kinds[Object->ClassPrivate->GetName()];
		}

		for (auto& [Kind, Count] : Kinds)
			Text += std::format(" {}x {}", Count, Kind);

		return Text.empty() ? " nothing" : Text;
	}

	// The map with the finished navmesh is one of the level's parts. On 12.61 it was announced but never came.
	inline void AskForMap()
	{
		static FishBots::FnCall Load("/Script/Engine.LevelStreaming.SetShouldBeLoaded"), Show("/Script/Engine.LevelStreaming.SetShouldBeVisible");
		int ListOffset = GetWorld()->GetOffset("StreamingLevels", false);
		std::string Text;
		int Total = 0;
		bool bListed = false;

		if (ListOffset != -1)
		{
			auto& List = GetWorld()->Get<TArray<UObject*>>(ListOffset);
			Total = List.Num();

			for (int i = 0; i < List.Num(); ++i)
			{
				auto Part = List.at(i);
				int AssetOffset = Part ? Part->GetOffset("WorldAsset", false) : -1;
				auto Name = AssetOffset != -1 ? Part->Get<TSoftObjectPtr<UObject>>(AssetOffset).SoftObjectPtr.ObjectID.AssetPathName.ToString() : std::string();

				if (Name.find("_Nav_") == std::string::npos)
					continue;

				Text += std::format(" [{} {}, should be loaded {}, visible {}, level {}]", Part->ClassPrivate->GetName(), Name, ReadBit(Part, "bShouldBeLoaded"), ReadBit(Part, "bShouldBeVisible"), Describe(ReadObject(Part, "LoadedLevel")));

				if (Name.find("Apollo_Nav_Gameplay") == std::string::npos)
					continue;

				bListed = true;

				if (auto Level = ReadObject(Part, "LoadedLevel"))
					Text += std::format(" which holds{} ({} shown)", ListActors(Level), ReadBit(Level, "bIsVisible"));

				if (Load.IsValid())
					Load.Reset().Set("bInShouldBeLoaded", true).Call(Part);

				if (Show.IsValid())
					Show.Reset().Set("bInShouldBeVisible", true).Call(Part);
			}
		}

		if (!bListed)
		{
			bool bSuccess = false;
			auto Part = ULevelStreamingDynamic::LoadLevelInstance(GetWorld(), L"/Game/Maps/Apollo_Nav_Gameplay", FVector(), FRotator(), &bSuccess);
			Text += std::format(" not in the list, asked for it ourselves: {} {}", bSuccess, Describe(Part));
		}

		LOG_INFO(LogAI, "Nav11: no finished navmesh yet, {} parts of the map (functions {} {}):{}", Total, Load.IsValid(), Show.IsValid(), Text);
	}

	// Once per match, when the server listens.
	inline void Check()
	{
		if (State.bChecked)
			return;

		if (bPrepared && GetSystem() && !HasRealNavMesh())
		{
			if (!State.bAskedForMap)
			{
				State.bAskedForMap = true;
				State.GiveUpTime = FishBots::Now() + 20.f;
				LogStatus("map loaded, no navmesh");
				LOG_INFO(LogAI, "Nav11: the world's AI system: {}.", Describe(ReadObject(GetWorld(), "AISystem")));
				AskForMap();
			}

			if (FishBots::Now() < State.GiveUpTime)
				return;

			LOG_WARN(LogAI, "Nav11: the finished navmesh didn't come in 20s.");
		}

		State.bChecked = true;
		LogStatus("map loaded");
		LOG_INFO(LogAI, "Nav11: the world's AI system: {}.", Describe(ReadObject(GetWorld(), "AISystem")));

		if (bPrepared && (!GetSystem() || !HasRealNavMesh()))
		{
			State.bRemade = true;
			Remake();
			LogStatus("after making our own");
			OpenBounds("opened", true);
		}

		// The map's settings can turn the limit off again.
		if (auto System = GetSystem(); System && bAroundBots && ReadBit(System, "bGenerateNavigationOnlyAroundNavigationInvokers") != "1")
		{
			LOG_WARN(LogAI, "Nav11: building wasn't limited to the area around bots; now it is.");
			AI26::SetBit(System, "bGenerateNavigationOnlyAroundNavigationInvokers", true);
		}

		AI26::ClearGuard();
	}

	// The navmesh is built around these. The game forgets a pawn by itself when it's gone.
	inline void Register(AActor* Pawn)
	{
		static FishBots::FnCall Call("/Script/NavigationSystem.NavigationSystemV1.RegisterNavigationInvoker");
		auto System = GetSystem();

		if (State.ReadyTime < 0.f)
			State.ReadyTime = FishBots::Now();

		static bool bNeedsBoxes = FindObject<UClass>(L"/Script/FortniteGame.AthenaNavInvokerBox") != nullptr; // Bodies are refused then, see PlaceBoxes.

		if (!bAroundBots || !Pawn || !System || !Call.IsValid() || bNeedsBoxes)
			return;

		auto Known = State.Invokers.find(Pawn);

		if (Known != State.Invokers.end() && Known->second == Pawn->InternalIndex)
			return;

		State.Invokers[Pawn] = Pawn->InternalIndex;
		Call.Reset().Set<AActor*>("Invoker", Pawn).Set<float>("TileGenerationRadius", 4000.f).Set<float>("TileRemovalRadius", 6000.f).Call(System);

		if (State.Registered++ == 0)
			LOG_INFO(LogAI, "Nav11: building around {}.", Pawn->GetName());
	}

	// From 12.00 on Athena's navigation system only gets an area to build in from its own kind of actor, a box (12.61's 0x1735A20 gives a
	// bot's body no area, so its navmesh stayed empty). One stands in each square of the map that has bots in it. The class has one
	// number, which is half its width.
	inline void PlaceBoxes(const std::vector<AActor*>& Pawns, float Time)
	{
		static auto BoxClass = FindObject<UClass>(L"/Script/FortniteGame.AthenaNavInvokerBox");
		static FishBots::FnCall Add("/Script/NavigationSystem.NavigationSystemV1.RegisterNavigationInvoker"), Remove("/Script/NavigationSystem.NavigationSystemV1.UnregisterNavigationInvoker");
		constexpr float Square = 5000.f, Reach = 3500.f;
		auto System = GetSystem();

		if (!bAroundBots || State.bNoBoxes || !BoxClass || !System || !Add.IsValid())
			return;

		static int SizeOffset = []()
		{
			int Offset = -1;
			std::string Text;

			for (auto Field = *(void**)(__int64(BoxClass) + Offsets::Children); Field; Field = GetNext(Field))
			{
				auto Kind = OldBuilds::KindOf(Field);

				if (Kind.find("Property") == std::string::npos)
					continue;

				int Place = *(int*)(__int64(Field) + Offsets::Offset_Internal);
				Text += std::format(" {} ({} 0x{:x})", GetFNameOfProp(Field)->ToString(), Kind, Place);

				if (Offset == -1 && Kind == "FloatProperty")
					Offset = Place;
			}

			if (Offset == -1 && (RvaOnBuild(12.61, 0x1735A20) || RvaOnBuild(12.00, 0x15C6C2F))) // read there on both
				Offset = 0x218;

			// Otherwise it's what the class adds to a plain actor, if that's no more than a number.
			auto Parent = BoxClass->GetSuperStruct();
			int Start = Parent ? Parent->GetPropertiesSize() : 0, Extra = Parent ? BoxClass->GetPropertiesSize() - Start : 0;
			auto Default = BoxClass->CreateDefaultObject();
			float Usual = Default && Extra >= 4 && Extra <= 16 ? Default->Get<float>(Start) : -1.f;
			LOG_INFO(LogAI, "Nav11: the box class adds {} bytes at 0x{:x} to {}; the first number there is {}.", Extra, Start, Parent ? Parent->GetName() : "nothing", Usual);

			if (Offset == -1 && Usual >= 0.f && Usual < 100000.f)
				Offset = Start;

			LOG_INFO(LogAI, "Nav11: the game's navmesh box has:{}; its size is at 0x{:x}.", Text.empty() ? " no fields of its own" : Text, Offset);
			return Offset;
		}();

		if (SizeOffset == -1)
		{
			State.bNoBoxes = true;
			return;
		}

		int Made = 0;

		for (auto Pawn : Pawns)
		{
			auto Place = Pawn->GetActorLocation();

			if (FishBots::Native::GetMovementMode(Cast<APawn>(Pawn)) != 1)
				continue;

			auto& Box = State.Boxes[{ (int)std::floor(Place.X / Square), (int)std::floor(Place.Y / Square) }];
			Box.LastUsed = Time;

			// A few at a time, because each one means a lot of building.
			if ((Box.Actor && FishBots::IsLive(Box.Actor, Box.Index)) || Made >= 3)
				continue;

			FVector Middle((std::floor(Place.X / Square) + 0.5f) * Square, (std::floor(Place.Y / Square) + 0.5f) * Square, Place.Z);
			Box.Actor = GetWorld()->SpawnActor<AActor>(BoxClass, Middle);
			auto Where = Box.Actor ? Box.Actor->GetActorLocation() : FVector();

			if (!Box.Actor || FishBots::Dist2D(Where, Middle) > 100)
			{
				LOG_WARN(LogAI, "Nav11: can't place the game's navmesh box ({}, at {:.0f} {:.0f} instead of {:.0f} {:.0f}).", Describe(Box.Actor), Where.X, Where.Y, Middle.X, Middle.Y);
				State.bNoBoxes = true;
				State.Boxes.clear();
				return;
			}

			Box.Index = Box.Actor->InternalIndex;

			if (State.BoxesMade == 0)
				LOG_INFO(LogAI, "Nav11: first navmesh box {} at {:.0f} {:.0f} {:.0f}, its size was {:.0f}, now {:.0f}.", Box.Actor->GetName(), Where.X, Where.Y, Where.Z, Box.Actor->Get<float>(SizeOffset), Reach);

			Box.Actor->Get<float>(SizeOffset) = Reach;
			Add.Reset().Set<AActor*>("Invoker", Box.Actor).Set<float>("TileGenerationRadius", Reach * 1.42f).Set<float>("TileRemovalRadius", Reach * 1.6f).Call(System);
			++State.BoxesMade;
			++Made;
		}

		for (auto It = State.Boxes.begin(); It != State.Boxes.end();)
		{
			if (Time < It->second.LastUsed + 60.f)
			{
				++It;
				continue;
			}

			if (It->second.Actor && FishBots::IsLive(It->second.Actor, It->second.Index))
			{
				if (Remove.IsValid())
					Remove.Reset().Set<AActor*>("Invoker", It->second.Actor).Call(System);

				It->second.Actor->K2_DestroyActor();
				++State.BoxesRemoved;
			}

			It = State.Boxes.erase(It);
		}
	}

	inline bool FindGround(const FVector& Place, FVector& Out)
	{
		static FishBots::FnCall Call("/Script/NavigationSystem.NavigationSystemV1.K2_ProjectPointToNavigation");
		auto System = GetSystem();

		if (!System || !Call.IsValid())
			return false;

		Call.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Set("Point", Place).Set("QueryExtent", FVector(200, 200, 400)).Call(System);

		if (!Call.Get<bool>("ReturnValue", false))
			return false;

		Out = Call.Get<FVector>("ProjectedLocation", FVector());
		return true;
	}

	inline std::string DescribeWalking(AController* Controller)
	{
		static FishBots::FnCall Status("/Script/AIModule.AIController.GetMoveStatus");
		auto Pawn = Controller->GetPawn();
		auto Movement = ReadObject(Pawn, "CharacterMovement");
		int ModeOffset = Movement ? Movement->GetOffset("MovementMode", false) : -1, SpeedOffset = Movement ? Movement->GetOffset("MaxWalkSpeed", false) : -1;

		if (Status.IsValid())
			Status.Reset().Call(Controller);

		return std::format("path following {} (0 idle, 1 waiting, 2 paused, 3 moving), movement mode {} (1 walking, 2 on navmesh, 3 falling), walking speed {:.0f}, role {}", Status.IsValid() ? (int)Status.Get<uint8>("ReturnValue", 0) : -1,
			ModeOffset != -1 ? (int)Movement->Get<uint8>(ModeOffset) : -1, SpeedOffset != -1 ? Movement->Get<float>(SpeedOffset) : -1.f, Pawn->GetOffset("Role", false) != -1 ? (int)Pawn->Get<uint8>(Pawn->GetOffset("Role", false)) : -1);
	}

	// The functions a class replaces from the one it is made from, as places in the exe, to read there.
	inline void LogReplaced(UObject* Object, const char* BaseClass, int Count)
	{
		auto Base = Object ? FindObject<UObject>(std::string("/Script/AIModule.Default__") + BaseClass) : nullptr;

		if (!Base)
			return;

		auto Start = __int64(GetModuleHandleW(0));
		std::string Text;

		for (int i = 0; i < Count; ++i)
		{
			if (Object->VFTable[i] != Base->VFTable[i])
				Text += std::format(" {}:0x{:x}<0x{:x}", i, __int64(Object->VFTable[i]) - Start, __int64(Base->VFTable[i]) - Start);
		}

		LOG_INFO(LogAI, "Nav11: {} (table at 0x{:x}) replaces of {}:{}", Object->ClassPrivate->GetName(), __int64(Object->VFTable) - Start, BaseClass, Text);
	}

	// What changed in an object, in steps of 8 bytes.
	inline std::string Compare(const std::vector<uint64>& Before, UObject* Object)
	{
		std::string Text;
		int Changes = 0;

		for (size_t i = 0; i < Before.size(); ++i)
		{
			uint64 Now = ((uint64*)Object)[i];

			if (Now != Before[i] && ++Changes <= 40)
				Text += std::format(" +0x{:x}: {:x} -> {:x}", i * 8, Before[i], Now);
		}

		return Text.empty() ? " nothing" : Text;
	}

	inline std::vector<uint64> Copy(UObject* Object)
	{
		auto Words = (uint64*)Object;
		return std::vector<uint64>(Words, Words + ((UStruct*)Object->ClassPrivate)->GetPropertiesSize() / 8);
	}

	// One bot is sent to a place by the game's path following, another is pushed directly. Together they show whether the map of
	// walkable ground, path following or the body itself is what doesn't work.
	inline void StartPushes(const std::vector<AController*>& Bots)
	{
		if (Bots.size() < 3)
			return;

		++State.PushRounds;
		auto Sent = Bots[1], Pushed = Bots[2];
		auto Place = Sent->GetPawn()->GetActorLocation();
		FVector Goal = Place, Found;

		for (auto& [X, Y] : std::vector<std::pair<float, float>>{ { 800.f, 0.f }, { -800.f, 0.f }, { 0.f, 800.f }, { 0.f, -800.f } })
		{
			FVector Try = Place;
			Try.X += X;
			Try.Y += Y;

			if (FindGround(Try, Found))
			{
				Goal = Found;
				break;
			}
		}

		bool bOnMap = FindGround(Place, Found);
		auto Follower = ReadObject(Sent, "PathFollowingComponent");

		if (State.PushRounds == 1)
		{
			LogReplaced(Follower, "PathFollowingComponent", 130);
			LogReplaced(Sent, "AIController", 260);
			OldBuilds::DumpFields(Follower ? Follower->ClassPrivate : nullptr, { "" });
		}

		auto Before = Follower ? Copy(Follower) : std::vector<uint64>();
		int Result = FishBots::Native::MoveToLocation(Sent, Goal, State.PushRounds == 1); // the second time in a straight line, without a path

		if (Follower)
		{
			LOG_INFO(LogAI, "Nav11: path following {} of {}, crowd manager {}; the request changed{}.", Follower->ClassPrivate->GetName(), Sent->GetName(), Describe(ReadObject(GetSystem(), "CrowdManager")), Compare(Before, Follower));
		}

		LOG_INFO(LogAI, "Nav11: {} stands {} the navmesh, sent {:.0f} away: {} (0 refused, 1 already there, 2 accepted); {}.", Sent->GetName(), bOnMap ? "on" : "NOT on", FishBots::Dist3D(Place, Goal), Result, DescribeWalking(Sent));
		LOG_INFO(LogAI, "Nav11: {} is pushed for 2s; {}.", Pushed->GetName(), DescribeWalking(Pushed));

		float Time = FishBots::Now();
		State.Pushed.push_back({ Sent, Sent->InternalIndex, Place, Time, false });
		State.Pushed.push_back({ Pushed, Pushed->InternalIndex, Pushed->GetPawn()->GetActorLocation(), Time, true });
	}

	inline void TickPushes(float Time)
	{
		static FishBots::FnCall Push("/Script/Engine.Pawn.AddMovementInput");

		for (size_t i = 0; i < State.Pushed.size();)
		{
			auto& One = State.Pushed[i];
			bool bLive = FishBots::IsLive(One.Controller, One.Index) && One.Controller->GetPawn();

			if (bLive && Time < One.Start + 2.f)
			{
				if (One.bInput && Push.IsValid())
					Push.Reset().Set("WorldDirection", FVector(1, 0, 0)).Set<float>("ScaleValue", 1.f).Set("bForce", true).Call(One.Controller->GetPawn());

				++i;
				continue;
			}

			if (bLive)
			{
				LOG_INFO(LogAI, "Nav11: {} moved {:.0f} after being {}; {}.", One.Controller->GetName(), FishBots::Dist3D(One.From, One.Controller->GetPawn()->GetActorLocation()),
					One.bInput ? "pushed" : "sent", DescribeWalking(One.Controller));
			}

			State.Pushed.erase(State.Pushed.begin() + i);
		}
	}

	// Bots need a navmesh under their feet. On 12.61 the one we had made stayed empty, so having one says nothing.
	inline void LookForBlind(const std::vector<AController*>& Bots)
	{
		bool bBlind = State.bBlind;
		int Sampled = 0, OnMap = 0;

		if (!State.bChecked)
			return;

		if (!HasRealNavMesh())
			bBlind = true;
		else
		{
			FVector Found;

			for (size_t i = 0, Step = Bots.size() / 12 + 1; i < Bots.size(); i += Step)
			{
				if (FishBots::Native::GetMovementMode(Bots[i]->GetPawn()) != 1) // not on the ground
					continue;

				++Sampled;
				OnMap += FindGround(Bots[i]->GetPawn()->GetActorLocation(), Found);
			}

			if (Sampled > 0)
			{
				State.SecondsOff = OnMap ? 0 : State.SecondsOff + 1;

				if (State.SecondsOff >= 5)
					bBlind = true;
				else if (OnMap * 2 >= Sampled)
					bBlind = false;
			}
		}

		if (bBlind == State.bBlind)
			return;

		State.bBlind = bBlind;
		static FLogBudget Budget{ 20 };

		if (Budget.Take())
			LOG_INFO(LogAI, "Nav11: {} of {} bots looked at stand on a navmesh, so they {}.", OnMap, Sampled, bBlind ? "walk in straight lines" : "use its paths");
	}

	inline void TickUnguarded()
	{
		Check();

		float Time = FishBots::Now();
		TickPushes(Time);

		if (Time < State.NextStatus)
			return;

		State.NextStatus = Time + 1.f;
		auto Controllers = FindActors(L"/Script/FortniteGame.FortAthenaAIBotController");
		std::vector<AController*> Bots;
		std::vector<AActor*> Pawns;

		for (auto Actor : Controllers)
		{
			auto Controller = (AController*)Actor;
			auto Pawn = Controller && !Controller->IsActorBeingDestroyed() ? Controller->GetPawn() : nullptr;

			if (!Pawn || Pawn->IsActorBeingDestroyed())
				continue;

			Register(Pawn);
			Pawns.push_back(Pawn);

			if (IsReady(Controller) && !IsGuard(Controller))
				Bots.push_back(Controller);
		}

		PlaceBoxes(Pawns, Time);
		LookForBlind(Bots);

		// Building takes a while. One round soon after it began and one later.
		if (State.ReadyTime >= 0.f && !Bots.empty() && State.StatusLogs < 3 && Time >= State.ReadyTime + 15.f * (1 + State.StatusLogs))
		{
			++State.StatusLogs;
			int OnMap = 0;
			FVector Found;

			for (auto Bot : Bots)
				OnMap += FindGround(Bot->GetPawn()->GetActorLocation(), Found);

			LogStatus("with bots");
			OpenBounds("with bots", false);
			LOG_INFO(LogAI, "Nav11: {} navmesh boxes placed, {} removed.", State.BoxesMade, State.BoxesRemoved);
			LOG_INFO(LogAI, "Nav11: {} of {} bots stand on the navmesh; {}: {}.", OnMap, Bots.size(), Bots[0]->GetName(), DescribeWalking(Bots[0]));

			if (State.PushRounds < 2)
				StartPushes(Bots);
		}
	}

	inline void Tick()
	{
		static bool bFailed = false;
		void* Address = nullptr;

		if (bFailed || AI26::HasFlag("-nobotnav"))
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogAI, "Nav11: caught a crash at exe+0x{:x}; off until the server restarts.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
