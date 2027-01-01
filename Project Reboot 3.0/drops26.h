#pragma once

// 26.x: combat caches, which replaced supply drops in Chapter 4. The function that should place them (StartAssignedObjectives) is
// an empty shell in this exe, so the server puts two on the ground around the third storm phase, inside the storm's next circle
// and not too far from a player, because only the ground there is loaded. -nocaches turns them off.
// How a cache goes in the real game: legendary at first, its loot drops to rare over 20 to 37 s, and opening it takes about 50 s.
// Supply drops came back in Season OG (27.x), which had no caches: there they come by themselves, two in every phase. On 26.30
// they need -supplydrops. -nosupplydrops turns them off.

#include "reboot.h"
#include "animals26.h"
#include "bytecodedump26.h"
#include "cachelogic26.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
#include "menu26.h"
#include "storm26.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Drops26
{
	constexpr int DropsPerPhase = 2, CachesPerMatch = 2, CachePhase = 2; // phases count from 0
	constexpr double DropHeight = 9000.0; // cm above the ground
	constexpr const char* CachePath = "/MidMatchAssignedGameplay/Items/Environmental/BGA_MidMatchAssignedObjective_Interaction_LootCache.BGA_MidMatchAssignedObjective_Interaction_LootCache_C";
	constexpr const char* DropPath = "/Game/Athena/SupplyDrops/AthenaSupplyDrop.AthenaSupplyDrop_C";

	struct FCache
	{
		AActor* Actor;
		int Index, Serial;
		ULONGLONG Since;
	};

	inline UClass* DropClass = nullptr;
	inline UClass* CacheClass = nullptr;
	inline std::vector<FCache> Caches;

	inline bool HasFlag(const char* Flag)
	{
		return std::string(GetCommandLineA()).find(Flag) != std::string::npos;
	}

	// The one that the map itself lists, for when the season keeps its supply drop elsewhere.
	inline UClass* GetMapsDropClass()
	{
		auto GameState = GetWorld()->GetGameState();
		int MapInfoOffset = GameState ? GameState->GetOffset("MapInfo", false) : -1;
		auto MapInfo = MapInfoOffset > 0 ? GameState->Get<UObject*>(MapInfoOffset) : nullptr;
		int ListOffset = MapInfo ? MapInfo->GetOffset("SupplyDropInfoList", false) : -1;

		if (ListOffset <= 0)
			return nullptr;

		auto& List = MapInfo->Get<TArray<UObject*>>(ListOffset);
		auto Info = List.Num() > 0 ? List.at(0) : nullptr;
		int ClassOffset = Info ? Info->GetOffset("SupplyDropClass", false) : -1;
		return ClassOffset > 0 ? Info->Get<UClass*>(ClassOffset) : nullptr;
	}

	// Takes a moment.
	inline void Load()
	{
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");

		bool bOG = RvaOnBuild(27.11, 1);

		if ((bOG || HasFlag("-supplydrops")) && !HasFlag("-nosupplydrops"))
		{
			DropClass = LoadObject<UClass>(std::string(DropPath), BlueprintClass);

			if (!DropClass)
				DropClass = GetMapsDropClass();
		}

		if (!bOG && !HasFlag("-nocaches"))
			CacheClass = LoadObject<UClass>(std::string(CachePath), BlueprintClass);

		if (DropClass)
			DropClass->AddToRoot();

		if (CacheClass)
		{
			CacheClass->AddToRoot();
			BytecodeDump26::DumpClass(CacheClass->CreateDefaultObject(), true); // how it's claimed, opened and filled
		}

		LOG_INFO(LogDev, "Drops: supply drop {}, combat cache {}.", DropClass ? "loaded" : "off", CacheClass ? "loaded" : "not loaded");
	}

	inline bool FindPlace(FVector& Result)
	{
		auto Players = Vehicles26::GetPlayerLocations();
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());
		AActor* Anyone = Controllers.Num() > 0 ? Controllers.at(0) : (AActor*)GetWorld()->GetGameMode(); // Nobody plays in a test match.
		Controllers.Free();

		if (Players.empty() || !Anyone || Storm26::Current < 0 || Storm26::Current >= (int)Storm26::Phases.size())
			return false;

		auto& Circle = Storm26::Phases[Storm26::Current];

		for (int Try = 0; Try < 20; ++Try)
		{
			auto At = Players[rand() % Players.size()];
			float Angle = FishBots::RandomRange(0.f, 6.283f), Far = FishBots::RandomRange(3500.f, 14000.f);
			At.X += std::cos(Angle) * Far;
			At.Y += std::sin(Angle) * Far;

			// The last tries take any place, for when nobody is near the circle.
			if (Try < 15 && std::hypot((double)At.X - Circle.Center.X, (double)At.Y - Circle.Center.Y) > Circle.Radius * 0.95)
				continue;

			if (!Animals26::FindGround(Anyone, At))
				continue;

			Result = At;
			return true;
		}

		return false;
	}

	inline AActor* Spawn(UClass* Class, const FVector& At)
	{
		FTransform Transform{};
		Transform.Translation = At;
		Transform.Scale3D = FVector(1, 1, 1);
		FRotator Facing{};
		Facing.Yaw = FishBots::RandomRange(-180.f, 180.f);
		Transform.Rotation = Facing.Quaternion();
		return GetWorld()->SpawnActor<AActor>(Class, Transform, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
	}

	// Writes down what a cache's values are whenever they change, to learn how it goes from claimed to open.
	inline void WatchCaches(ULONGLONG Time)
	{
		static std::map<UObject*, std::map<std::string, std::string>> Last;
		static std::ofstream Out;
		static const std::unordered_map<uint64, UObject*> NoObjects;

		for (auto& Cache : Caches)
		{
			auto Item = GetItemByIndex(Cache.Index);

			if (!Item || Item->Object != Cache.Actor || Item->SerialNumber != Cache.Serial || Cache.Actor->IsActorBeingDestroyed())
				continue;

			if (!Out.is_open())
			{
				wchar_t Temp[MAX_PATH]{};
				GetTempPathW(MAX_PATH, Temp);
				auto Folder = std::filesystem::path(Temp) / L"FishMP";
				std::error_code Error;
				std::filesystem::create_directories(Folder, Error);
				Out.open(Folder / L"caches.txt");
			}

			for (UStruct* Class = Cache.Actor->ClassPrivate; Class; Class = Class->GetSuperStruct())
			{
				auto ClassName = ((UObject*)Class)->GetName();

				if (ClassName == "BuildingActor" || ClassName == "Actor")
					break;

				for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
				{
					auto Line = Menu26::DescribeField(Cache.Actor, Property, Cache.Actor->ClassPrivate->GetPropertiesSize(), NoObjects);
					auto& Before = Last[Cache.Actor][ClassName + "." + GetFNameOfProp(Property)->ToString()];

					if (Before == Line)
						continue;

					Before = Line;
					Out << (Time - Cache.Since) / 1000 << " s, " << Cache.Actor->GetName() << ", " << ClassName << ": " << Line;
				}
			}

			Out.flush();
		}
	}

	inline void TickUnguarded()
	{
		static ULONGLONG NextTry = 0, NextLook = 0;
		static bool bLoaded = false;
		static int Phase = -1, DropsLeft = 0, CachesMade = 0, Misses = 0;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !LivingWorld26::bStarted && RvaOnBuild(26.30, 1))
			return;

		if (!bLoaded) // before anybody joins
		{
			bLoaded = true;
			Load();
			return;
		}

		if (GameState->GetGamePhase() < EAthenaGamePhase::Warmup || Vehicles26::GetPlayerLocations().empty())
			return;

		if (Time >= NextLook && !Caches.empty())
		{
			NextLook = Time + 2000;
			WatchCaches(Time);
		}

		if (GameState->GetGamePhase() != EAthenaGamePhase::SafeZones || Storm26::bStopped || Storm26::Current < 0)
			return;

		if (Phase != Storm26::Current)
		{
			Phase = Storm26::Current;
			DropsLeft = Phase < 6 ? DropsPerPhase : 0; // the last circles are too small
			Misses = 0;
			NextTry = Time + 15000;
		}

		if (Time < NextTry)
			return;

		bool bCache = CacheClass && Phase >= CachePhase && Phase <= CachePhase + 1 && CachesMade < CachesPerMatch;

		if (!bCache && (!DropClass || DropsLeft <= 0) || Misses >= 10)
			return;

		NextTry = Time + 20000;
		FVector At{};

		if (!FindPlace(At))
		{
			NextTry = Time + 5000;

			if (++Misses == 10)
				LOG_WARN(LogDev, "Drops: found no open ground in storm phase {}.", Phase + 1);

			return;
		}

		auto Place = At;

		if (!bCache)
			Place.Z += DropHeight;

		auto Actor = Spawn(bCache ? CacheClass : DropClass, Place);
		LOG_INFO(LogDev, "Drops: {} {} at {:.0f} {:.0f} {:.0f} in storm phase {}.", bCache ? "combat cache" : "supply drop", Actor ? Actor->GetName() : "refused by the game", (double)At.X, (double)At.Y, (double)At.Z, Phase + 1);

		if (bCache)
		{
			++CachesMade;

			if (Actor)
			{
				Caches.push_back({ Actor, Actor->InternalIndex, Vehicles26::GetSerial(Actor), Time });
				CacheLogic26::Add(Actor);
			}
		}
		else
			--DropsLeft;
	}

	inline void Tick()
	{
		static bool bFailed = false;
		static ULONGLONG Next = 0;

		CacheLogic26::Tick();

		if (bFailed || !RvaOnBuild(26.30, 1) && !RvaOnBuild(27.11, 1) || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "Drops: caught a crash at exe+0x{:x}, so there are no more this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
