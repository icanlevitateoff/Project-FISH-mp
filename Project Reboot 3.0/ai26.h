#pragma once

// 26.x: what Fortnite's own bots (fishbots_native.h) need from the world and that a client build leaves out.
//
//   - A navmesh. The bots' navmesh actor (AthenaNavMesh, agent "Phoebe") refuses to spawn because its class says it
//     isn't for clients, and the game files have no built navmesh. PrepareNavigation lets it spawn and turns on
//     building at runtime, only around the bots (navigation invokers), because the whole island would be too much.
//   - The player bot service. The GameMode creates its AI services from AISettings.AIServices, which is empty on our
//     server. SetupServices uses the playlist's list and adds AthenaAIServicePlayerBots to it.
//
// Everything checks what it finds first, and logs and leaves the game as it was when something doesn't match.

#include "reboot.h"
#include "Actor.h"
#include "FortGameModeAthena.h"
#include "FortGameStateAthena.h"
#include "fishbots.h"

namespace AI26
{
	inline bool bNavigationPrepared = false;

	inline bool IsSupported() { return Fortnite_Version >= 26 && Fortnite_Version < 27; }

	// 27.11 and 28.00 get the navmesh too, but not the player bot service. 28.00's exe has the same function table there as
	// 26.30's, so 27.11 in between should as well; PrepareNavigation checks the function before it changes anything.
	inline bool WantsNavmesh() { return Fortnite_Version >= 26 && Fortnite_Version < 28 || Is2800(); }

	// Off switches on the server's command line: -nobotnav, -nobotservice.
	inline bool HasFlag(const char* Flag) { return std::string(GetCommandLineA()).find(Flag) != std::string::npos; }

	// Crash guard: a file written before the first change below and deleted once the server is ready. If it's still there
	// at the next start, that start never finished, so this one runs without the changes (and the one after tries again).
	inline bool bSkipThisRun = false;

	inline std::wstring GetGuardPath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		return Folder + L"\\ai26-starting.txt";
	}

	inline void StartGuard()
	{
		static bool bStarted = false;

		if (bStarted)
			return;

		bStarted = true;
		auto Path = GetGuardPath();

		if (GetFileAttributesW(Path.c_str()) != INVALID_FILE_ATTRIBUTES)
		{
			DeleteFileW(Path.c_str());
			bSkipThisRun = true;
			LOG_WARN(LogAI, "AI26: the last server start didn't finish, so this one runs without the bots' navmesh and AI services.");
			return;
		}

		auto File = CreateFileW(Path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (File != INVALID_HANDLE_VALUE)
			CloseHandle(File);
	}

	inline void ClearGuard()
	{
		if (!bSkipThisRun)
			DeleteFileW(GetGuardPath().c_str());
	}

	inline UObject* FindDefault(const std::string& Class)
	{
		for (auto Module : { "FortniteGame", "FortniteAI", "NavigationSystem", "Engine" })
		{
			if (auto Default = FindObject<UObject>(std::string("/Script/") + Module + ".Default__" + Class))
				return Default;
		}

		return nullptr;
	}

	inline bool SetBit(UObject* Object, const std::string& Name, bool Value)
	{
		int Offset = Object ? Object->GetOffset(Name, false) : -1;

		if (Offset == -1)
			return false;

		Object->SetBitfieldValue(Offset, GetFieldMask(Object->GetProperty(Name, false)), Value);
		return true;
	}

	// Before the match map opens: the navigation system and its navmesh are created while it loads.
	inline void PrepareNavigation()
	{
		if (!WantsNavmesh() || bNavigationPrepared)
			return;

		StartGuard();

		if (bSkipThisRun || HasFlag("-nobotnav"))
			return;

		auto NavMesh = FindDefault("AthenaNavMesh");
		auto Actor = FindDefault("Actor");

		if (!NavMesh || !Actor)
		{
			LOG_WARN(LogAI, "AI26: no AthenaNavMesh class; bots get no navmesh.");
			return;
		}

		// AActor::NeedsLoadForClient. AthenaNavMesh overrides it with a function that only returns false, which many
		// other classes share, so its table entry is changed instead of the function.
		constexpr int NeedsLoadForClientIndex = 0x108 / 8;
		auto& Entry = NavMesh->VFTable[NeedsLoadForClientIndex];
		auto Code = (uint8*)Entry;
		bool bReturnsFalse = (Code[0] == 0x32 || Code[0] == 0x30 || Code[0] == 0x33 || Code[0] == 0x31) && Code[1] == 0xC0 && Code[2] == 0xC3;

		if (!bReturnsFalse)
		{
			LOG_WARN(LogAI, "AI26: AthenaNavMesh's client check isn't the expected function ({:x} {:x} {:x}); bots get no navmesh.", (int)Code[0], (int)Code[1], (int)Code[2]);
			return;
		}

		int GenerationOffset = NavMesh->GetOffset("RuntimeGeneration", false);

		if (GenerationOffset == -1)
		{
			LOG_WARN(LogAI, "AI26: AthenaNavMesh has no RuntimeGeneration; bots get no navmesh.");
			return;
		}

		// Without this the whole island would be built, so it has to work on the class the engine really uses before the
		// navmesh is allowed to spawn. The named classes cover maps that pick their own.
		auto Engine = GetEngine();
		int ClassOffset = Engine ? Engine->GetOffset("NavigationSystemClass", false) : -1;
		auto SystemClass = ClassOffset != -1 ? Engine->Get<UClass*>(ClassOffset) : nullptr;

		if (!SystemClass || !SetBit(FindDefault(SystemClass->GetName()), "bGenerateNavigationOnlyAroundNavigationInvokers", true))
		{
			LOG_WARN(LogAI, "AI26: can't limit navmesh building to the area around bots ({}); bots get no navmesh.",
				SystemClass ? SystemClass->GetName() : "no navigation system class");
			return;
		}

		for (auto Name : { "NavigationSystemV1", "AthenaNavSystem", "FortNavSystem" })
			SetBit(FindDefault(Name), "bGenerateNavigationOnlyAroundNavigationInvokers", true);

		NavMesh->Get<uint8>(GenerationOffset) = 2; // ERuntimeGenerationType::Dynamic

		DWORD OldProtection = 0, Unused = 0;

		if (!VirtualProtect(&Entry, sizeof(void*), PAGE_READWRITE, &OldProtection))
		{
			LOG_WARN(LogAI, "AI26: could not change AthenaNavMesh's function table; bots get no navmesh.");
			return;
		}

		Entry = Actor->VFTable[NeedsLoadForClientIndex];
		VirtualProtect(&Entry, sizeof(void*), OldProtection, &Unused);

		bNavigationPrepared = true;
		LOG_INFO(LogAI, "AI26: the bots' navmesh may spawn now, built at runtime around bots (navigation system {}, client check now exe+0x{:x}).",
			SystemClass->GetName(), __int64(Entry) - __int64(GetModuleHandleW(0)));
	}

	inline bool ClassIsOrDerives(UStruct* Class, UStruct* Base)
	{
		for (; Class; Class = Class->GetSuperStruct())
		{
			if (Class == Base)
				return true;
		}

		return false;
	}

	inline UObject* GetNavigationSystem()
	{
		static int Offset = GetWorld()->GetOffset("NavigationSystem", false);
		return Offset == -1 ? nullptr : GetWorld()->Get<UObject*>(Offset);
	}

	// Once per match: the playlist is set, but the game hasn't created its AI services yet.
	inline void SetupServices(AFortGameModeAthena* GameMode, UObject* Playlist)
	{
		if (!IsSupported() || !GameMode || bSkipThisRun || HasFlag("-nobotservice"))
			return;

		auto ServiceClass = FindObject<UClass>(L"/Script/FortniteAI.AthenaAIServicePlayerBots");
		int SettingsOffset = GameMode->GetOffset("AISettings", false);

		if (!ServiceClass || SettingsOffset == -1)
		{
			LOG_WARN(LogAI, "AI26: no player bot service on this build.");
			return;
		}

		// AthenaAISettings* FortPlaylistAthena::GetAISettings(): resolves the playlist's soft pointer, loading it if needed.
		static auto GetSettings = (UObject* (*)(UObject*))Memcury::Scanner::FindPattern(
			"48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 81 C1 38 0D 00 00 33 DB 48 8D 71 08 39 1E 74 5C E8", false).Get();

		auto& Settings = GameMode->Get<UObject*>(SettingsOffset);
		auto PlaylistSettings = GetSettings && Playlist ? GetSettings(Playlist) : nullptr;

		if (PlaylistSettings)
			Settings = PlaylistSettings;

		int ServicesOffset = Settings ? Settings->GetOffset("AIServices", false) : -1;

		if (ServicesOffset == -1)
		{
			LOG_WARN(LogAI, "AI26: the GameMode has no AI settings; no player bot service.");
			return;
		}

		// We fill the lobby ourselves; the service must not add bots of its own.
		if (!SetBit(FindDefault("AthenaAIServicePlayerBots"), "bDoSpawnBotFlow", false))
		{
			LOG_WARN(LogAI, "AI26: can't turn off the service's own bot spawning, so it isn't added.");
			return;
		}

		// The navmesh keeps building around the bots, so "wait until it's done" could hold the service up for good.
		if (!SetBit(FindDefault("AthenaAIServicePlayerBots"), "bWaitForNavmeshToBeLoaded", false))
		{
			LOG_WARN(LogAI, "AI26: can't turn off the player bot service's wait for the navmesh; it may start late.");
		}

		auto& Services = Settings->Get<TArray<UClass*>>(ServicesOffset);
		bool bListed = false;
		int Kept = 0, Total = Services.Num();

		for (int i = 0; i < Total; ++i)
		{
			auto Class = Services.at(i);

			// Classes that didn't load are null in the list, and the game crashes creating a service of a null class.
			if (!Class || !Class->IsValidLowLevel())
			{
				LOG_WARN(LogAI, "AI26: AI service {} of {} isn't loaded, skipping it.", i + 1, Total);
				continue;
			}

			LOG_INFO(LogAI, "AI26: AI service {} of {}: {}.", i + 1, Total, Class->GetName());
			Services.at(Kept++) = Class;

			if (ClassIsOrDerives(Class, ServiceClass))
			{
				SetBit(FindDefault(Class->GetName()), "bDoSpawnBotFlow", false);
				bListed = true;
			}
		}

		if (Kept < Total)
			Services.RemoveAt(Kept, Total - Kept); // Only the leftover tail: RemoveAt doesn't move entries.

		if (!bListed)
			Services.Add(ServiceClass);

		LOG_INFO(LogAI, "AI26: AI settings {} ({}), {} services, player bots {}.", Settings->GetName(),
			PlaylistSettings ? "from the playlist" : "the GameMode's own", Services.Num(), bListed ? "already listed" : "added");
	}

	// With the player bot service, RunBehaviorTree refuses every bot until the service has "activated bot brains". That
	// needs an AI population tracker, which our server doesn't have, so the flag is set here once the services have started.
	inline void ActivateBotBrains(UObject* Service)
	{
		constexpr int TrackerOffset = 0xCB0, BrainsActiveOffset = 0x8F0; // 26.30; the flag has no name to look up.

		if (!Service || Fortnite_Version != 26.30)
			return;

		if (Service->GetOffset("CachedAIPopulationTracker", false) != TrackerOffset)
		{
			LOG_WARN(LogAI, "AI26: the player bot service has another layout; its bots may not start.");
			return;
		}

		auto& bActive = Service->Get<uint8>(BrainsActiveOffset);

		if (bActive == 0)
		{
			bActive = 1;
			LOG_INFO(LogAI, "AI26: bot brains activated.");
		}
		else if (bActive != 1)
		{
			LOG_WARN(LogAI, "AI26: unexpected bot brain flag {}; left alone.", (int)bActive);
		}
	}

	inline int CountActors(const char* Class, std::vector<AActor*>* Out = nullptr)
	{
		auto Default = FindDefault(Class);

		if (!Default)
			return 0;

		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Default->ClassPrivate);
		int Num = Actors.Num();

		for (int i = 0; Out && i < Num; ++i)
			Out->push_back(Actors.at(i));

		Actors.Free();
		return Num;
	}

	inline FVector GetHalfSize(AActor* Actor)
	{
		static FishBots::FnCall Bounds("/Script/Engine.Actor.GetActorBounds");
		Bounds.Reset().Set("bOnlyCollidingComponents", false).Call(Actor);
		return Bounds.Get<FVector>("BoxExtent", FVector());
	}

	// A NavMeshBoundsVolume over the whole island. A volume made in a running game has no shape, so it borrows a cube's and is
	// scaled until it's big enough. Building stays limited to the area around bots.
	inline AActor* MakeBounds()
	{
		constexpr double Wide = 150000, High = 25000;
		static FishBots::FnCall SetScale("/Script/Engine.Actor.SetActorScale3D"), SetMobility("/Script/Engine.SceneComponent.SetMobility");
		auto Default = FindDefault("NavMeshBoundsVolume");
		auto Cube = LoadObject<UObject>(L"/Engine/BasicShapes/Cube.Cube", FindObject<UClass>(L"/Script/Engine.StaticMesh"));
		int ShapeOffset = Cube ? Cube->GetOffset("BodySetup", false) : -1;
		auto Shape = ShapeOffset != -1 ? Cube->Get<UObject*>(ShapeOffset) : nullptr;

		if (!Default || !Shape || !SetScale.IsValid() || !SetMobility.IsValid())
		{
			LOG_WARN(LogAI, "AI26: can't make bounds for the navmesh (class {}, cube {}, its shape {}).", Default != nullptr, Cube != nullptr, Shape != nullptr);
			return nullptr;
		}

		auto Volume = GetWorld()->SpawnActor<AActor>((UClass*)Default->ClassPrivate, FVector(0, 0, 10000), FQuat(), FVector(1, 1, 1),
			CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
		int BrushOffset = Volume ? Volume->GetOffset("BrushComponent", false) : -1;
		auto Brush = BrushOffset != -1 ? Volume->Get<UObject*>(BrushOffset) : nullptr;
		int BodyOffset = Brush ? Brush->GetOffset("BrushBodySetup", false) : -1;

		if (BodyOffset == -1)
		{
			LOG_WARN(LogAI, "AI26: can't make bounds for the navmesh (volume {}, brush {}).", Volume != nullptr, Brush != nullptr);
			return nullptr;
		}

		Brush->Get<UObject*>(BodyOffset) = Shape;
		SetMobility.Reset().Set("NewMobility", (uint8)2).Call(Brush); // Movable: a static one keeps its size.
		SetScale.Reset().Set("NewScale3D", FVector(2, 2, 2)).Call(Volume);
		auto Half = GetHalfSize(Volume);

		if (Half.X < 1 || Half.Y < 1 || Half.Z < 1)
		{
			LOG_WARN(LogAI, "AI26: the navmesh's bounds stay empty.");
			return nullptr;
		}

		SetScale.Reset().Set("NewScale3D", FVector(2 * Wide / Half.X, 2 * Wide / Half.Y, 2 * High / Half.Z)).Call(Volume);
		return Volume;
	}

	// 27.11: the navigation system stops before it makes a navmesh when the map has no bounds for one (AthenaNavSystem's
	// OnWorldInitDone, read in the exe). So give it some and let it start again: it gathers them itself then.
	inline void StartNavigationAgain()
	{
		static auto Address = RvaOnBuild(27.11, 0xA5DB7E4);
		auto NavSystem = GetNavigationSystem();

		if (!Address || !bNavigationPrepared || !NavSystem || CountActors("AthenaNavMesh") > 0)
			return;

		auto CountBounds = [&]() { return NavSystem->Get<int>(0x158) - NavSystem->Get<int>(0x184); }; // registered ones, only known on this build
		std::vector<AActor*> Volumes;
		CountActors("NavMeshBoundsVolume", &Volumes);
		std::string Text;
		bool bUsable = false;

		for (auto Volume : Volumes)
		{
			auto Half = GetHalfSize(Volume);
			bUsable |= Half.X > 10000 && Half.Y > 10000;
			Text += std::format(" [{} half size {:.0f} {:.0f} {:.0f}, flags {:x}]", Volume->GetName(), (double)Half.X, (double)Half.Y, (double)Half.Z, (int)Volume->Get<uint8>(0x5C));
		}

		LOG_INFO(LogAI, "AI26: no navmesh; {} bounds in the map, {} registered:{}", Volumes.size(), CountBounds(), Text.empty() ? " none" : Text);

		if (!bUsable)
		{
			auto Volume = MakeBounds();

			if (!Volume)
				return;

			auto Half = GetHalfSize(Volume);
			LOG_INFO(LogAI, "AI26: made bounds of our own, half size {:.0f} {:.0f} {:.0f}.", (double)Half.X, (double)Half.Y, (double)Half.Z);
		}

		// Without this limit the whole island would be built.
		if (!SetBit(NavSystem, "bGenerateNavigationOnlyAroundNavigationInvokers", true))
		{
			LOG_WARN(LogAI, "AI26: can't limit building to the area around bots, so nothing is built.");
			return;
		}

		constexpr uint8 GameMode = 1; // FNavigationSystemRunMode
		((void(*)(UObject*, uint8))Address)(NavSystem, GameMode);
		LOG_INFO(LogAI, "AI26: started the navigation system again: {} bounds registered, {} navmesh(es).", CountBounds(), CountActors("AthenaNavMesh"));
	}

	// What actually exists, logged just before the server starts listening.
	inline void LogStatus()
	{
		if (!WantsNavmesh())
			return;

		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { StartNavigationAgain(); }, nullptr, &Address))
			LOG_ERROR(LogAI, "AI26: caught a crash while starting the navigation system again at 0x{:x} (exe+0x{:x}).", __int64(Address), __int64(Address) - __int64(GetModuleHandleW(0)));

		ClearGuard();

		auto Path = FishBots::NativeAI::FindAIFnPath("AthenaAIBlueprintLibrary.GetAIServicePlayerBots");
		auto Library = FindDefault("AthenaAIBlueprintLibrary");
		UObject* Service = nullptr;

		if (IsSupported() && !Path.empty() && Library)
		{
			FishBots::FnCall Call(Path);
			Call.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Call(Library);
			Service = Call.Get<UObject*>("ReturnValue", nullptr);
		}

		ActivateBotBrains(Service);

		auto NavSystem = GetNavigationSystem();
		int NavMeshes = 0;

		if (auto Default = FindDefault("AthenaNavMesh"))
		{
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Default->ClassPrivate);
			NavMeshes = Actors.Num();
			Actors.Free();
		}

		LOG_INFO(LogAI, "AI26: player bot service {}, navigation system {}, {} navmesh(es).", Service ? Service->GetName() : "MISSING",
			NavSystem ? NavSystem->GetName() : "MISSING", NavMeshes);
	}

	// Builds the navmesh around a bot's pawn. The game drops the registration by itself when the pawn is destroyed.
	inline void RegisterInvoker(AActor* Pawn)
	{
		if (!bNavigationPrepared || !Pawn)
			return;

		auto NavSystem = GetNavigationSystem();
		static FishBots::FnCall Register("/Script/NavigationSystem.NavigationSystemV1.RegisterNavigationInvoker");

		if (!NavSystem || !Register.IsValid())
			return;

		Register.Reset().Set<AActor*>("Invoker", Pawn).Set<float>("TileGenerationRadius", 5000.f).Set<float>("TileRemovalRadius", 7000.f).Call(NavSystem);
	}
}
