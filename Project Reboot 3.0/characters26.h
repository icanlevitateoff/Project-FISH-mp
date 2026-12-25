#pragma once

// 26.x: bosses, their guards and the characters to talk to. In the real game the living world manager picks an event for each of
// its places on the map, by the place's tags, and the event names the AI to make. The manager can't do that in this exe
// (animals26.h), so this does: the events were read from the manager's tables, and the map's places stream in around the players.
// Talking to a character doesn't work yet. (-nocharacters turns this off.)

#include "reboot.h"
#include "ai26.h"
#include "animals26.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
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
		Animals26::FEvent Data;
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

	inline std::vector<FEvent> Events;
	inline std::map<std::string, FPlace> Places;

	inline bool Matches(UObject* Place, UObject* Event)
	{
		static FishBots::FnCall Call("/Script/GameplayTags.BlueprintGameplayTagLibrary.DoesContainerMatchTagQuery");
		static auto Library = FindObject<UObject>("/Script/GameplayTags.Default__BlueprintGameplayTagLibrary");
		static auto ContainerStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTagContainer");
		static auto QueryStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTagQuery");
		int TagsOffset = Place->GetOffset("FiltersTags", false), QueryOffset = Event->GetOffset("ProviderFiltersTagQuery", false);
		int ContainerAt = Call.Offset("TagContainer"), QueryAt = Call.Offset("TagQuery");

		if (!Call.IsValid() || !Library || !ContainerStruct || !QueryStruct || TagsOffset == -1 || QueryOffset == -1 || ContainerAt == -1 || QueryAt == -1)
			return false;

		int ContainerSize = ContainerStruct->GetPropertiesSize(), QuerySize = QueryStruct->GetPropertiesSize();
		Call.Reset();

		if (ContainerAt + ContainerSize > (int)Call.Params.size() || QueryAt + QuerySize > (int)Call.Params.size())
			return false;

		// Only borrowed for the call: it copies what it needs, and the buffer is zeroed before the next one.
		memcpy(Call.Params.data() + ContainerAt, (uint8*)Place + TagsOffset, ContainerSize);
		memcpy(Call.Params.data() + QueryAt, (uint8*)Event + QueryOffset, QuerySize);
		Call.Call(Library);
		return Call.Get<bool>("ReturnValue", false);
	}

	inline void PickEvents()
	{
		std::string Names;

		for (auto& Event : Animals26::LivingEvents)
		{
			bool bGuards = Animals26::Has(Event.Name, { "Hopscotch", "RadioTower", "Guard" }) && !Animals26::Has(Event.Name, { "_BB", "_BL", "_Club" });

			if (Animals26::Has(Event.Name, { "Dirtbike", "GetAwayCar" })) // vehicles, see vehicles26.h
				continue;

			if (!bGuards && !Animals26::Has(Event.Name, { "Tandem", "Hopscotch", "Boss" }))
				continue;

			Events.push_back({ Event, bGuards });

			if (Names.size() < 1500)
				Names += " " + Event.Name.substr(Event.Name.find('/') + 1);
		}

		LOG_INFO(LogDev, "Characters: {} events for bosses, guards and characters:{}.", Events.size(), Names.empty() ? " none" : Names);
	}

	// The places that are loaded now.
	inline void FindPlaces()
	{
		static UClass* Classes[] = { FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldPointProvider"), FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldStaticPointProvider"),
			FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldVolume") };
		static FLogBudget Budget{ 40 };
		static bool bLogged = false;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "Characters: classes of places: {} {} {}.", Classes[0] != nullptr, Classes[1] != nullptr, Classes[2] != nullptr);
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

				for (int e = 0; e < (int)Events.size(); ++e)
				{
					if (GetObjectByIndex(Events[e].Data.Index) != Events[e].Data.Object || !Matches(Actor, Events[e].Data.Object))
						continue;

					Place.Events.push_back(e);

					if (Names.size() < 300)
						Names += " " + Events[e].Data.Name.substr(Events[e].Data.Name.find('/') + 1);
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
		static bool bPicked = false;
		static FPlace* Waiting = nullptr; // map entries don't move
		static FVector WaitingAt{};
		static std::vector<AActor*> Before;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		// Bots are recognised by their controllers when they show up, so not before all of them are there.
		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Aircraft || GameState->GetGamePhase() > EAthenaGamePhase::SafeZones || FishBots::NativeAI::HasPending())
			return;

		if (!bPicked)
		{
			bPicked = true;
			PickEvents();
		}

		auto Players = Vehicles26::GetPlayerLocations();

		if (Events.empty() || Players.empty())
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
				LOG_INFO(LogDev, "Characters: {} is here ({} of {}).", (*Found)->GetName(), Event.Data.Name, Waiting->Name);
				Waiting = nullptr;
			}
			else if (Time - RequestedAt > 10000)
			{
				LOG_WARN(LogDev, "Characters: asked for {}, but nobody came.", Event.Data.Name);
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
					if (Events[e].Failures < 2 && (Events[e].Uses == 0 || Events[e].bGuards && Events[e].Uses < 12))
						Free.push_back(e);
				}

				if (Free.empty())
					continue;

				Place.Event = Free[rand() % Free.size()];
				++Events[Place.Event].Uses;
			}

			auto& Event = Events[Place.Event];

			if (Place.NextSpawner >= Event.Data.Spawners.size())
				continue;

			static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			auto& Spawner = Event.Data.Spawners[Place.NextSpawner];
			Animals26::FKind Kind{ Spawner.substr(Spawner.rfind('.') + 1), LoadObject<UClass>(Spawner, BlueprintClass) };
			auto At = Place.At;
			At.X += 150.0 * Place.NextSpawner; // next to each other
			At.Z += 100;
			++Place.NextSpawner;
			RequestedAt = Time;
			Before = GetPawnsAt(At);

			if (!Kind.Class || !Animals26::IsSpawnerData(Kind.Class) || !Animals26::Request(Kind, At))
			{
				LOG_WARN(LogDev, "Characters: {} {} for {}.", Kind.Name, Kind.Class ? "was refused by the AI spawner" : "can't be loaded", Event.Data.Name);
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
