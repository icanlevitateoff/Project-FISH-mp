#pragma once

// 26.x: bosses, their guards and the characters to talk to. In the real game the living world manager picks an event for each of
// its places on the map, and the event names the AI to make. The manager can't do that in this exe (animals26.h), so this goes by
// the places' tags. They stream in around the players. Talking to a character doesn't work yet. (-nocharacters turns this off.)

#include "reboot.h"
#include "ai26.h"
#include "animals26.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
#include "finder.h"
#include "hooking.h"
#include "vehicles26.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Characters26
{
	constexpr double SpawnDistance = 12000.0, RemoveDistance = 30000.0; // cm
	constexpr size_t MostAtOnce = 24;

	struct FEvent
	{
		std::string Name; // the tag of its places
		std::vector<std::string> Spawners;
		bool bGuards = false; // may be used at many places; bosses and characters only at one
		int Uses = 0, Failures = 0;
	};

	struct FCharacter
	{
		AActor* Actor;
		int Index, Serial;
	};

	// A place of the living world.
	struct FPlace
	{
		std::string Name; // the actor's, which stays the same when it streams out and in
		FVector At{};
		std::vector<int> Events; // the ones its tags allow
		int Event = -1; // the one it got
		size_t NextSpawner = 0;
		std::vector<FCharacter> Characters;
	};

	// Who belongs at a place, by its tag: characters stand at places with their name. The bosses and guards of the heist bases are a guess.
	inline std::vector<std::string> GetSpawnersFor(const std::string& Tag)
	{
		const std::string Prefix = "Athena.AI.SpawnLocation.", Guards = "/HeistBaseGuards/AI/NPCs/HeistBaseGuardHenchman/";

		if (!Tag.starts_with(Prefix))
			return {};

		auto Make = [](const std::string& Folder, const std::string& Name) { return Folder + Name + "." + Name + "_C"; };
		auto Name = Tag.substr(Prefix.size());

		if (Name.starts_with("Tandem."))
		{
			Name = Name.substr(7);
			return { Make("/NPCLibraryCh4/NPCs/" + Name + "/", "BP_AIBotSpawnerData_NPC_" + (Name == "BlazerVeil" ? "BlazerVei" : Name) + "_Ch4") };
		}

		if (Name == "Boss.Vampire")
			return { Make("/VampireBoss/NPCs/VampireBoss/", "BP_AIBSD_VampireBoss") };

		if (Name.starts_with("Hopscotch.BB") || Name.starts_with("Hopscotch.BL"))
			return { Make("/HeistBaseGuards/AI/NPCs/HeistBaseGuardBoss/", "BP_AIBSD_NPC_HeistBaseGuard_Boss") };

		if (Name.starts_with("Hopscotch.BG.Mega"))
			return { Make(Guards + "Takeover/", "BP_AIBSD_NPC_RhombCamo_Club_Mega") };

		if (Name.starts_with("Hopscotch.BG.Slap"))
			return { Make(Guards + "Takeover/", "BP_AIBSD_NPC_RhombCamo_Club_Slappy") };

		if (Name.starts_with("Hopscotch.BG.Temple"))
			return { Make(Guards + "Takeover/", "BP_AIBSD_NPC_RhombCamo_Club_Temple") };

		if (Name.starts_with("Hopscotch.BG"))
			return { Make(Guards, "BP_AIBSD_NPC_RhombGuard") };

		return {};
	}

	inline std::vector<std::string> GetTags(AActor* Place)
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		int TagSize = TagStruct ? TagStruct->GetPropertiesSize() : 0, Offset = Place->GetOffset("FiltersTags", false);
		std::vector<std::string> Result;

		if (Offset == -1 || TagSize < 4 || TagSize > (int)sizeof(FName))
			return Result;

		auto& Tags = Place->Get<TArray<uint8>>(Offset); // a tag container starts with its tags

		for (int i = 0; i < Tags.Num() && i < 16; ++i)
		{
			FName Tag{};
			memcpy(&Tag, (uint8*)Tags.Data + (size_t)i * TagSize, TagSize);
			Result.push_back(Tag.ToString());
		}

		return Result;
	}

	// A character's own behaviour (ai_behavior) is written in Verse. Nothing runs Verse on our server, so the game gets no task for
	// its OnBegin and writes to it anyway: Agent Jones crashed the server at 04:16 on 25 December. This is the component's
	// BeginPlay without that part, which is what the game does itself for an owner without Verse. The character just stands there.
	inline void __fastcall BehaviorBeginPlayHook(UObject* Behavior)
	{
		((void(__fastcall*)(UObject*))RvaOnBuild(26.30, 0x982F920))(Behavior); // finds its owner
		static FLogBudget Budget{ 5 };

		if (Budget.Take())
			LOG_INFO(LogDev, "Characters: {} doesn't start, there is no Verse here.", Behavior->GetFullName());
	}

	// Without this no character may be made.
	inline bool Install()
	{
		auto Addr = RvaOnBuild(26.30, 0x982F9B0);
		static const uint8 Expected[] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x55, 0x57, 0x41, 0x56 };
		return Addr && !memcmp((void*)Addr, Expected, sizeof(Expected)) && Hooking::MinHook::Hook((PVOID)Addr, (PVOID)BehaviorBeginPlayHook, nullptr, "VerseBehaviorBeginPlay");
	}

	inline std::vector<FEvent> Events;
	inline std::map<std::string, FPlace> Places;

	// The places that are loaded now.
	inline void FindPlaces()
	{
		static UClass* Classes[] = { FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaPatrolPathPointProvider") };
		static FLogBudget Budget{ 90 };
		static bool bLogged = false;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "Characters: class of places found: {}.", Classes[0] != nullptr);
		}

		for (auto Class : Classes)
		{
			if (!Class)
				continue;

			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);

				if (!Actor)
					continue;

				auto [Found, bNew] = Places.try_emplace(Actor->GetPathName());

				if (!bNew)
					continue;

				auto& Place = Found->second;
				Place.Name = Actor->GetName();
				Place.At = Actor->GetActorLocation();
				std::string Names;

				for (auto& Tag : GetTags(Actor))
				{
					auto Spawners = GetSpawnersFor(Tag);

					if (Spawners.empty())
						continue;

					auto Known = std::find_if(Events.begin(), Events.end(), [&](const FEvent& Event) { return Event.Name == Tag; });

					if (Known == Events.end())
						Known = Events.insert(Events.end(), FEvent{ Tag, Spawners, Tag.find("Hopscotch.BG") != std::string::npos });

					Place.Events.push_back((int)(Known - Events.begin()));
					Names += " " + Tag;
				}

				if (!Place.Events.empty() && Budget.Take())
					LOG_INFO(LogDev, "Characters: {} at {:.0f} {:.0f} {:.0f} is for{}.", Place.Name, (double)Place.At.X, (double)Place.At.Y, (double)Place.At.Z, Names);
			}

			Actors.Free();
		}
	}

	inline double ToNearest(const std::vector<FVector>& Players, const FVector& At)
	{
		double Best = 1e12;

		for (auto& Player : Players)
			Best = (std::min)(Best, Vehicles26::Distance(Player, At));

		return Best;
	}

	inline bool IsAlive(const FCharacter& Character)
	{
		auto Item = GetItemByIndex(Character.Index);
		return Item && Item->Object == Character.Actor && Item->SerialNumber == Character.Serial && !Character.Actor->IsActorBeingDestroyed();
	}

	inline std::vector<AActor*> GetPawnsAt(const FVector& At)
	{
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		auto Pawns = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PawnClass);
		std::vector<AActor*> Result;

		for (int i = 0; i < Pawns.Num(); ++i)
		{
			if (Pawns.at(i) && Vehicles26::Distance(Pawns.at(i)->GetActorLocation(), At) < 1500)
				Result.push_back(Pawns.at(i));
		}

		Pawns.Free();
		return Result;
	}

	inline void TickUnguarded()
	{
		static ULONGLONG RequestedAt = 0, NextLook = 0;
		static FPlace* Waiting = nullptr; // map entries don't move
		static FVector WaitingAt{};
		static std::vector<AActor*> Before;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		// Bots are recognised by their controllers when they show up, so not before all of them are there.
		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Aircraft || GameState->GetGamePhase() > EAthenaGamePhase::SafeZones || FishBots::NativeAI::HasPending())
			return;

		static bool bInstalled = Install();

		if (!bInstalled)
			return;

		auto Players = Vehicles26::GetPlayerLocations();

		if (Players.empty())
			return;

		if (Waiting)
		{
			auto& Event = Events[Waiting->Event];
			auto Now = GetPawnsAt(WaitingAt);
			auto Found = std::find_if(Now.begin(), Now.end(), [&](AActor* Pawn) { return std::find(Before.begin(), Before.end(), Pawn) == Before.end(); });

			if (Found != Now.end())
			{
				Waiting->Characters.push_back({ *Found, (*Found)->InternalIndex, Vehicles26::GetSerial(*Found) });
				AI26::RegisterInvoker(*Found);
				LOG_INFO(LogDev, "Characters: {} is here ({} of {}).", (*Found)->GetName(), Event.Name, Waiting->Name);
				Waiting = nullptr;
			}
			else if (Time - RequestedAt > 10000)
			{
				LOG_WARN(LogDev, "Characters: asked for {}, but nobody came.", Event.Name);
				++Event.Failures;
				Waiting = nullptr;
			}

			return;
		}

		if (Time >= NextLook)
		{
			NextLook = Time + 5000;
			FindPlaces();
		}

		size_t Alive = 0;

		for (auto& [Path, Place] : Places)
		{
			if (Place.Characters.empty())
				continue;

			std::erase_if(Place.Characters, [](const FCharacter& Character) { return !IsAlive(Character); });

			// Nobody around: the ground is unloaded there. They come back with the next visitor.
			if (!Place.Characters.empty() && ToNearest(Players, Place.At) > RemoveDistance)
			{
				for (auto& Character : Place.Characters)
					Character.Actor->K2_DestroyActor();

				Place.Characters.clear();
				Place.NextSpawner = 0;
			}

			Alive += Place.Characters.size();
		}

		if (Alive >= MostAtOnce || Time - RequestedAt < 1500)
			return;

		for (auto& [Path, Place] : Places)
		{
			if (Place.Events.empty() || ToNearest(Players, Place.At) > SpawnDistance)
				continue;

			if (Place.Event == -1)
			{
				std::vector<int> Free;

				for (int e : Place.Events)
				{
					if (Events[e].Failures < 2 && (Events[e].Uses == 0 || Events[e].bGuards && Events[e].Uses < 40))
						Free.push_back(e);
				}

				if (Free.empty())
					continue;

				Place.Event = Free[rand() % Free.size()];
				++Events[Place.Event].Uses;
			}

			auto& Event = Events[Place.Event];

			if (Place.NextSpawner >= Event.Spawners.size())
				continue;

			static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			auto& Spawner = Event.Spawners[Place.NextSpawner];
			Animals26::FKind Kind{ Spawner.substr(Spawner.rfind('.') + 1), LoadObject<UClass>(Spawner, BlueprintClass) };
			auto At = Place.At;
			At.X += 150.0 * Place.NextSpawner; // next to each other
			At.Z += 100;
			++Place.NextSpawner;
			RequestedAt = Time;
			Before = GetPawnsAt(At);

			if (!Kind.Class || !Animals26::IsSpawnerData(Kind.Class) || !Animals26::Request(Kind, At))
			{
				LOG_WARN(LogDev, "Characters: {} {} for {}.", Kind.Name, Kind.Class ? "was refused by the AI spawner" : "can't be loaded", Event.Name);
				++Event.Failures;
				return;
			}

			LOG_INFO(LogDev, "Characters: asked for {} at {} ({} ms).", Kind.Name, Place.Name, GetTickCount64() - Time);
			WaitingAt = At;
			Waiting = &Place;
			return;
		}
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nocharacters") != std::string::npos;
		static ULONGLONG Next = 0;

		if (bOff || !RvaOnBuild(26.30, 1) || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 500;
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Characters: caught a crash at exe+0x{:x}, so there are no more this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
