#pragma once

// 26.x: combat caches and the characters to talk to never show up, and nothing in the logs says what should place them. So write
// down what the map has: every kind of blueprint actor around the players, and the loaded blueprints that sound right.
// Goes to %TEMP%/FishMP/mapactors.txt, rewritten once a minute when there's something new. (-nomapactors turns it off.)

#include "reboot.h"
#include "Class.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include "UObjectArray.h"
#include "vehicles26.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

namespace MapActors26
{
	struct FKind
	{
		std::set<std::string> Names; // of the placed actors, to count each once
		std::string Path, Parents, First;
	};

	inline std::map<std::string, FKind> Kinds;
	inline std::set<std::string> Loaded;
	inline std::set<std::string> Places; // where the living world wants something, and the tags that say what

	inline std::string GetParents(UStruct* Class)
	{
		std::string Parents;

		for (int i = 0; Class && i < 6; ++i, Class = Class->GetSuperStruct())
			Parents += (i ? " < " : "") + ((UObject*)Class)->GetName();

		return Parents;
	}

	// The loaded blueprints. Looks at every object, so only once and in the lobby.
	inline void FindLoaded()
	{
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");

		for (int i = 0; ChunkedObjects && BlueprintClass && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object || Object->ClassPrivate != BlueprintClass)
				continue;

			auto Name = Object->GetName();

			for (auto Part : { "Cache", "MMObj", "NPC", "Npc", "Conversation", "HotSpot", "Hotspot", "DropPod", "SupplyDrop", "Midmatch", "AISpawner" })
			{
				if (Name.find(Part) == std::string::npos)
					continue;

				Loaded.insert(Object->GetPathName() + " : " + GetParents((UStruct*)Object));
				break;
			}
		}
	}

	// The tags of one of the living world's places, or an empty text for any other actor.
	inline std::string DescribePlace(AActor* Actor)
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		int TagSize = TagStruct ? TagStruct->GetPropertiesSize() : 0;
		int Offset = Actor->GetOffset("FiltersTags", false);

		if (Offset == -1 || TagSize < 4 || TagSize > (int)sizeof(FName))
			return "";

		auto At = Actor->GetActorLocation();
		auto Line = std::format("{} at {:.0f} {:.0f} {:.0f}:", ((UObject*)Actor->ClassPrivate)->GetName(), (double)At.X, (double)At.Y, (double)At.Z);
		auto& Tags = Actor->Get<TArray<uint8>>(Offset); // a tag container starts with its tags

		for (int i = 0; i < Tags.Num() && i < 16; ++i)
		{
			FName Tag{};
			memcpy(&Tag, (uint8*)Tags.Data + (size_t)i * TagSize, TagSize);
			Line += " " + Tag.ToString();
		}

		return Line;
	}

	inline bool FindPlaced()
	{
		static auto ActorClass = FindObject<UClass>(L"/Script/Engine.Actor");
		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ActorClass);
		std::unordered_map<UObject*, FKind*> Known; // by class, null for the ones to leave out
		std::unordered_map<UObject*, bool> IsPlace;
		bool bNew = false;

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Actor = Actors.at(i);

			if (!Actor || !Actor->ClassPrivate)
				continue;

			auto Class = (UObject*)Actor->ClassPrivate;
			auto [Found, bFirst] = Known.try_emplace(Class, nullptr);

			if (bFirst)
			{
				auto Name = Class->GetName();

				IsPlace[Class] = GetParents((UStruct*)Class).find("PointProvider") != std::string::npos;

				if (Name.ends_with("_C") || Name.find("LivingWorld") != std::string::npos || Name.find("Patrol") != std::string::npos || Name.find("Spawner") != std::string::npos)
				{
					auto [Kind, bUnseen] = Kinds.try_emplace(Name);
					Found->second = &Kind->second;

					if (bUnseen)
					{
						bNew = true;
						auto At = Actor->GetActorLocation();
						Kind->second.Path = Class->GetPathName();
						Kind->second.Parents = GetParents((UStruct*)Class);
						Kind->second.First = std::format("{:.0f} {:.0f} {:.0f}", (double)At.X, (double)At.Y, (double)At.Z);
					}
				}
			}

			if (IsPlace[Class])
			{
				if (auto Line = DescribePlace(Actor); !Line.empty() && Places.insert(Line).second)
					bNew = true;
			}

			if (Found->second && Found->second->Names.size() < 100)
				Found->second->Names.insert(Actor->GetName());
		}

		Actors.Free();
		return bNew;
	}

	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0, PlayersSince = 0;
		auto Time = GetTickCount64();

		if (Time < Next)
			return;

		Next = Time + 5000;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup || Vehicles26::GetPlayerLocations().empty())
			return;

		if (!PlayersSince)
			PlayersSince = Time;

		if (Time - PlayersSince < 8000)
			return;

		static bool bLooked = false;

		if (!bLooked && GameState->GetGamePhase() == EAthenaGamePhase::Warmup)
		{
			bLooked = true;
			FindLoaded();
			LOG_INFO(LogDev, "Map actors: {} loaded blueprints could be caches or characters, looked for {} ms.", Loaded.size(), GetTickCount64() - Time);
			return;
		}

		Next = Time + 60000;
		auto Started = GetTickCount64();

		if (!FindPlaced())
			return;

		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::filesystem::path(Temp) / L"FishMP";
		std::error_code Error;
		std::filesystem::create_directories(Folder, Error);
		std::ofstream Out(Folder / L"mapactors.txt");
		Out << "Loaded blueprints:\n";

		for (auto& Line : Loaded)
			Out << "  " << Line << "\n";

		Out << "\nPlaced actors (counted up to 100), first seen at, class, parents:\n";

		for (auto& [Name, Kind] : Kinds)
			Out << "  " << Kind.Names.size() << "x " << Name << " at " << Kind.First << ", " << Kind.Path << " : " << Kind.Parents << "\n";

		Out << "\nPlaces of the living world:\n";

		for (auto& Line : Places)
			Out << "  " << Line << "\n";

		LOG_INFO(LogDev, "Map actors: wrote down {} kinds and {} places in {} ms.", Kinds.size(), Places.size(), GetTickCount64() - Started);
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nomapactors") != std::string::npos;

		if (bOff || !RvaOnBuild(26.30, 1))
			return;

		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Map actors: caught a crash at exe+0x{:x}, stopped looking.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
