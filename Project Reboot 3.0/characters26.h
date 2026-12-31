#pragma once

// 26.x: bosses, their guards and the characters to talk to. In the real game the living world manager picks an event for each of
// its places on the map, and the event names the AI to make. The manager can't do that in this exe (animals26.h), so this goes by
// the places' tags. They stream in around the players. Talking to a character doesn't work yet. On 28.00 bosses28.h says who belongs
// where. (-nocharacters turns this off.)

#include "reboot.h"
#include "ai26.h"
#include "animals26.h"
#include "fortnitemares26.h"
#include "bosses28.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
#include "vehicles26.h"
#include "verse26.h"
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
		if (Is2800())
		{
			auto Spawner = Bosses28::FindFor(Tag);
			return Spawner ? std::vector<std::string>{ Spawner->Path } : std::vector<std::string>();
		}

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

		if (Name == "Boss.Vampire" && Fortnitemares26::IsHidden())
			return {}; // the Kado Thorne of the event

		if (Name == "Boss.Vampire")
			return { Make("/VampireBoss/NPCs/VampireBoss/", "BP_AIBSD_VampireBoss") };

		if (Name.starts_with("Hopscotch.BB"))
			return { Make("/HeistBaseGuards/AI/NPCs/HeistBaseGuardBoss/", "BP_AIBSD_NPC_HeistBaseGuard_Boss") };

		// Lieutenants. Their pawns are named after these tags.
		if (Name.starts_with("Hopscotch.BL.Mega"))
			return { Make(Guards + "Takeover/", "BP_AIBSD_NPC_RhombCamo_Club_Mega") };

		if (Name.starts_with("Hopscotch.BL.Slap"))
			return { Make(Guards + "Takeover/", "BP_AIBSD_NPC_RhombCamo_Club_Slappy") };

		if (Name.starts_with("Hopscotch.BL.Temple"))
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

				std::string AllTags;

				for (auto& Tag : GetTags(Actor))
				{
					AllTags += " " + Tag;
					auto Spawners = GetSpawnersFor(Tag);

					if (Spawners.empty())
						continue;

					auto Known = std::find_if(Events.begin(), Events.end(), [&](const FEvent& Event) { return Event.Name == Tag; });

					if (Known == Events.end())
						Known = Events.insert(Events.end(), FEvent{ Tag, Spawners, Tag.find("Hopscotch.BG") != std::string::npos || Is2800() && !Bosses28::IsBoss(Spawners[0]) });

					Place.Events.push_back((int)(Known - Events.begin()));
					Names += " " + Tag;
				}

				if (Place.Events.empty() && Is2800() && Budget.Take())
					LOG_INFO(LogDev, "Characters: {} at {:.0f} {:.0f} {:.0f} is for nobody we know, its tags:{}.", Place.Name, (double)Place.At.X, (double)Place.At.Y, (double)Place.At.Z, AllTags.empty() ? " none" : AllTags);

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

	// 28.00: a file from before the first of them until a while later. If it's there at a start, the last server didn't get that far, and
	// this one goes without them. True if they may come.
	inline std::wstring GetFilePath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		return Folder + L"\\bosses28-starting.txt";
	}

	inline bool StartFile()
	{
		static int Result = -1;

		if (Result == -1)
		{
			Result = GetFileAttributesW(GetFilePath().c_str()) == INVALID_FILE_ATTRIBUTES;

			if (!Result)
			{
				DeleteFileW(GetFilePath().c_str());
				LOG_WARN(LogDev, "Bosses: the last server stopped soon after its first one came, so there are none this time. The next match tries again.");
			}
		}

		return Result == 1;
	}

	inline void WatchFile(ULONGLONG RequestedAt)
	{
		static ULONGLONG FirstAt = 0;
		static bool bCleared = false;

		if (!Is2800() || bCleared || !RequestedAt)
			return;

		if (!FirstAt)
		{
			FirstAt = RequestedAt;
			auto File = CreateFileW(GetFilePath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

			if (File != INVALID_HANDLE_VALUE)
				CloseHandle(File);
		}
		else if (GetTickCount64() - FirstAt > 60000)
		{
			bCleared = true;
			DeleteFileW(GetFilePath().c_str());
		}
	}

	// A stronghold gets the guard with its card at the place closest to its lock.
	inline void AddMissingBosses(const std::vector<FVector>& Players)
	{
		Bosses28::FindStrongholds(Players);
		std::vector<std::string> Used;

		for (auto& Event : Events)
		{
			if (Event.Uses > 0)
				Used.insert(Used.end(), Event.Spawners.begin(), Event.Spawners.end());
		}

		Bosses28::FStronghold* Where = nullptr;
		auto Spawner = Bosses28::FindMissing(Players, Used, SpawnDistance, Where);

		if (!Spawner || !Where)
			return;

		FPlace Place;
		Place.Name = "the vault of " + Where->Name;
		Place.At = Where->At;
		double Best = 5000;

		for (auto& [Path, Other] : Places)
		{
			if (double Distance = Vehicles26::Distance(Other.At, Where->At); Distance < Best)
			{
				Best = Distance;
				Place.At = Other.At;
			}
		}

		Events.push_back({ "Stronghold." + Where->Name, { Spawner->Path } });
		Place.Events.push_back((int)Events.size() - 1);
		Places.try_emplace("Stronghold." + Where->Name, Place);
	}

	inline void TickUnguarded()
	{
		static ULONGLONG RequestedAt = 0, NextLook = 0;
		static FPlace* Waiting = nullptr; // map entries don't move
		static FVector WaitingAt{};
		static std::vector<AActor*> Before;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (Is2800() && GameState)
		{
			static bool bFound = false;

			if (!bFound && GameState->GetCurrentPlaylist()) // before anybody joins
			{
				bFound = true;
				Bosses28::FindSpawners();
				LivingWorld26::bStarted = !Bosses28::Spawners.empty(); // their loot and skins wait for this
			}

			if (Bosses28::Spawners.empty())
				return;

			WatchFile(RequestedAt);
			Bosses28::OpenDoors();
		}

		// Bots are recognised by their controllers when they show up, so not before all of them are there.
		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Aircraft || GameState->GetGamePhase() > EAthenaGamePhase::SafeZones || FishBots::NativeAI::HasPending())
			return;

		if (Is2800() ? !StartFile() : !Verse26::InstallGuard())
			return;

		auto Players = Vehicles26::GetPlayerLocations();

		if (Players.empty())
			return;

		if (Waiting)
		{
			auto& Event = Events[Waiting->Event];
			auto Now = GetPawnsAt(WaitingAt);
			auto Found = std::find_if(Now.begin(), Now.end(), [&](AActor* Pawn) { return std::find(Before.begin(), Before.end(), Pawn) == Before.end(); });

			// The spawner can put them down further away. This one is told about them directly.
			if (Is2800())
			{
				Now.clear();

				if (auto Pawn = Bosses28::TakeCame(RequestedAt))
					Now.push_back(Pawn);

				Found = Now.begin();
			}

			if (Found != Now.end())
			{
				Waiting->Characters.push_back({ *Found, (*Found)->InternalIndex, Vehicles26::GetSerial(*Found) });
				AI26::RegisterInvoker(*Found);

				if (Is2800() && Waiting->NextSpawner > 0)
					Bosses28::OnArrived(*Found, Event.Spawners[Waiting->NextSpawner - 1], Event.Name);

				LOG_INFO(LogDev, "Characters: {} is here ({} of {}), {:.0f} m from the place.", (*Found)->GetName(), Event.Name, Waiting->Name, Vehicles26::Distance((*Found)->GetActorLocation(), WaitingAt) / 100.0);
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

			if (Is2800())
				AddMissingBosses(Players);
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
					// 28.00: two tags can mean the same boss.
					if (Is2800() && !Events[e].bGuards && std::any_of(Events.begin(), Events.end(), [&](const FEvent& Other) { return Other.Uses > 0 && Other.Spawners == Events[e].Spawners; }))
						continue;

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

		if (bOff || !RvaOnBuild(26.30, 1) && !Is2800() || GetTickCount64() < Next)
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
