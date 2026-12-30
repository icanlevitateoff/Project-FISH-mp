#pragma once

// 12.00, 12.61 and 13.40: henchmen and bosses. The game keeps their places in its own map pieces (/Game/Athena/AI/MANG/), and its bot
// manager can make them with everything: body, gun, name and behaviour tree. In the test matches nobody ever asked it to, and Reboot's
// way (a plain match bot in their clothes) left them without a brain. So:
//   - Whoever asks for one now gets the manager's own (FortServerBotManagerAthena.cpp).
//   - If nobody asks within half a minute of the bus, the places on the map are filled from here, near players (or bots in a test).
// They aren't part of the match: no bus, no storm goal, no place in the count (Nav11::IsGuard). The game's tree walks them, and
// fight11.h shoots for them. Log lines start with "Guards12:". -nohenchmen turns this off.

#include "reboot.h"
#include "bytecodedump26.h"
#include "fight11.h"
#include "FortAthenaAIBotCustomizationData.h"
#include "FortServerBotManagerAthena.h"
#include "gamebots11.h"
#include "nav11.h"
#include "oldbuilds.h"
#include "testmode.h"
#include "vehicles26.h"
#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Guards12
{
	constexpr float GameMayAsk = 30.f;    // Seconds after the bus starts.
	constexpr double SpawnReach = 20000;  // cm
	constexpr int MostAlive = 40;

	struct FSpot
	{
		UObject* Data = nullptr;
		int DataIndex = -1;
		FVector Place;
		FRotator Facing;
		std::string From;
		bool bDone = false;
	};

	struct FGuard
	{
		int Index = -1, PawnIndex = -1;
		AFortPlayerPawnAthena* Pawn = nullptr;
		FVector Place;
		float Since = 0.f;
		bool bReady = false;
	};

	struct FState
	{
		UObject* World = nullptr;
		bool bLooked = false;
		std::vector<FSpot> Spots;
		std::map<AController*, FGuard> Guards;
		float BusAt = -1.f, NextTick = 0.f, NextSpawn = 0.f, NextLog = 0.f;
		int Made = 0, Refused = 0, Died = 0, InARow = 0;
	};

	inline FState State;

	inline bool IsOff()
	{
		static bool bOff = !UsesGameBots() || Fortnite_Version < 12 || AI26::HasFlag("-nohenchmen");
		return bOff;
	}

	// The map piece an actor belongs to.
	inline std::string GetPiece(AActor* Actor)
	{
		UObject* Outer = Actor;

		while (Outer->OuterPrivate)
			Outer = Outer->OuterPrivate;

		return Outer->GetName();
	}

	// All loaded bot descriptions (BotData_MANG_...), and their object numbers.
	inline std::map<UObject*, int> ListDescriptions()
	{
		std::map<UObject*, int> Found;
		auto DataClass = UFortAthenaAIBotCustomizationData::StaticClass();

		for (int i = 0; ChunkedObjects && DataClass && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = GetObjectByIndex(i);

			if (Object && Object->ClassPrivate && !(Object->ObjectFlags & 0x10) && Object->IsA(DataClass)) // 0x10: a class's defaults
				Found[Object] = i;
		}

		return Found;
	}

	// The first bot description in a piece of memory. Only compares, never follows what it finds.
	inline UObject* FindIn(const std::map<UObject*, int>& Descriptions, __int64 Start, int Size, int* Where = nullptr)
	{
		for (int At = 0; At + 8 <= Size; At += 8)
		{
			auto Known = Descriptions.find(*(UObject**)(Start + At));

			if (Known == Descriptions.end())
				continue;

			if (Where)
				*Where = At;

			return Known->first;
		}

		return nullptr;
	}

	// Which field holds the bot isn't known, so look through all of the actor. Lists are only logged: their entries aren't at the actor's place.
	inline void LookForSpots()
	{
		static auto ActorClass = FindObject<UClass>(L"/Script/Engine.Actor");
		static auto PawnClass = FindObject<UClass>(L"/Script/Engine.Pawn");
		static auto ControllerClass = FindObject<UClass>(L"/Script/Engine.Controller");
		auto Descriptions = ListDescriptions();
		std::map<UObject*, bool> Pieces; // by level
		std::map<std::string, int> Kinds;
		std::set<UClass*> Described;
		auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ActorClass);
		int Inside = 0;

		for (int i = 0; i < All.Num(); ++i)
		{
			auto Actor = All.at(i);

			if (!Actor || !Actor->OuterPrivate || !Actor->ClassPrivate || PawnClass && Actor->IsA(PawnClass) || ControllerClass && Actor->IsA(ControllerClass))
				continue;

			auto Known = Pieces.find(Actor->OuterPrivate);

			if (Known == Pieces.end())
				Known = Pieces.emplace(Actor->OuterPrivate, GetPiece(Actor).find("MANG") != std::string::npos).first;

			if (!Known->second)
				continue;

			++Inside;
			auto Class = (UClass*)Actor->ClassPrivate;
			++Kinds[Class->GetName()];
			bool bDescribe = Described.size() < 12 && Described.insert(Class).second;
			std::string Links;
			int Where = 0;

			if (auto Data = FindIn(Descriptions, __int64(Actor), Class->GetPropertiesSize(), &Where))
			{
				State.Spots.push_back({ Data, Descriptions[Data], Actor->GetActorLocation(), Actor->GetActorRotation(), Actor->GetName() });

				if (bDescribe)
					Links += std::format(" {} (at 0x{:x})", Data->GetFullName(), Where);
			}

			for (auto Struct = (UStruct*)Class; bDescribe && Struct && (UObject*)Struct != (UObject*)ActorClass; Struct = Struct->GetSuperStruct())
			{
				for (auto Field = *(void**)(__int64(Struct) + Offsets::Children); Field; Field = GetNext(Field))
				{
					auto Kind = OldBuilds::KindOf(Field);

					int Offset = Kind == "ObjectProperty" || Kind == "ClassProperty" || Kind == "ArrayProperty" ? *(int*)(__int64(Field) + Offsets::Offset_Internal) : -1;

					if (Offset == -1)
						continue;

					if (Kind != "ArrayProperty")
					{
						if (auto Value = Actor->Get<UObject*>(Offset))
							Links += std::format(" {}={}", GetFNameOfProp(Field)->ToString(), Value->GetFullName());

						continue;
					}

					auto& List = Actor->Get<TArray<uint8>>(Offset); // Only its start and length are used.

					if (List.Num() <= 0 || List.Num() > 1000)
						continue;

					Links += std::format(" {}[{}]", GetFNameOfProp(Field)->ToString(), List.Num());
					int Size = List.Num() * 8;

					if (auto Data = !IsBadReadPtr(List.Data, Size) ? FindIn(Descriptions, __int64(List.Data), Size, &Where) : nullptr)
						Links += std::format(" with {} (at 0x{:x})", Data->GetName(), Where);
				}
			}

			if (bDescribe)
			{
				LOG_INFO(LogBots, "Guards12: {} in {} points to:{}", Actor->GetName(), GetPiece(Actor), Links.empty() ? " nothing" : Links);
				OldBuilds::DumpFields(Class, { "" });
				BytecodeDump26::DumpClass(Actor); // only with -dumpscripts
			}
		}

		All.Free();
		std::string Text;

		for (auto& [Name, Count] : Kinds)
			Text += std::format(" {} x{}", Name, Count);

		LOG_INFO(LogBots, "Guards12: {} actors in the henchmen's map pieces, {} places with a bot to make.{}", Inside, State.Spots.size(), Text);

		// Which descriptions are loaded at all. The match's own bots each have one too, those aren't from a file.
		int Listed = 0;

		for (auto& [Data, Index] : Descriptions)
		{
			auto Name = Data->GetFullName();

			if (Name.find("/Game/") != std::string::npos && ++Listed <= 40)
				LOG_INFO(LogBots, "Guards12: loaded bot description {}.", Name);
		}

		LOG_INFO(LogBots, "Guards12: {} bot descriptions, {} from the game's files.", Descriptions.size(), Listed);

		if (auto DataClass = UFortAthenaAIBotCustomizationData::StaticClass())
			OldBuilds::DumpFields(DataClass, { "" });
	}

	inline void SpawnNear(float Time)
	{
		static FishBots::FnCall Spawn("/Script/FortniteGame.FortServerBotManagerAthena.SpawnBot");
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto Manager = GameMode ? (UObject*)GameMode->GetServerBotManager() : nullptr;

		if (!Spawn.IsValid() || !Manager || State.InARow >= 5 || (int)State.Guards.size() >= MostAlive)
			return;

		auto Watchers = Vehicles26::GetPlayerLocations();

		if (TestMode::IsOn()) // Nobody but bots in there.
		{
			for (auto& [Controller, Place] : GameBots11::Match.LastPlaces)
				Watchers.push_back(Place);
		}

		for (auto& Spot : State.Spots)
		{
			if (Spot.bDone || std::none_of(Watchers.begin(), Watchers.end(), [&](const FVector& At) { return FishBots::Dist2D(At, Spot.Place) < SpawnReach; }))
				continue;

			Spot.bDone = true;

			if (!FishBots::IsLive(Spot.Data, Spot.DataIndex))
				continue;

			Spawn.Reset().Set("InSpawnLocation", Spot.Place).Set("InSpawnRotation", Spot.Facing).Set<UObject*>("InBotData", Spot.Data).Call(Manager);
			auto Pawn = Spawn.Get<AActor*>("ReturnValue", nullptr);
			++(Pawn ? State.Made : State.Refused);
			State.InARow = Pawn ? 0 : State.InARow + 1;

			if (State.Made + State.Refused <= 15)
				LOG_INFO(LogBots, "Guards12: {} from {} at {:.0f} {:.0f} {:.0f}: {}.", Spot.Data->GetName(), Spot.From, (double)Spot.Place.X, (double)Spot.Place.Y, (double)Spot.Place.Z, Pawn ? Pawn->GetName() : "refused");

			State.NextSpawn = Time + 0.5f; // One at a time.
			return;
		}
	}

	inline void Look(float Time)
	{
		std::map<AController*, FGuard> Now;

		for (auto Actor : Nav11::FindActors(L"/Script/FortniteGame.FortAthenaAIBotController"))
		{
			auto Controller = (AController*)Actor;

			if (!Controller || Controller->IsActorBeingDestroyed() || !Nav11::IsGuard(Controller))
				continue;

			auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());

			if (!Pawn || Pawn->IsActorBeingDestroyed() || Pawn->GetHealth() <= 0.f)
				continue;

			auto Found = State.Guards.find(Controller);
			auto Guard = Found != State.Guards.end() && Found->second.Index == Controller->InternalIndex ? Found->second : FGuard{ Controller->InternalIndex, Pawn->InternalIndex, Pawn, {}, Time };
			Guard.Pawn = Pawn;
			Guard.PawnIndex = Pawn->InternalIndex;
			Guard.Place = Pawn->GetActorLocation();

			if (!Guard.bReady && Time - Guard.Since >= 1.f)
			{
				Guard.bReady = true;
				bool bBrain = Nav11::ReadObject(Controller, "BrainComponent") != nullptr;

				if (!bBrain)
				{
					GameBots11::MarkManagerReady(Controller);
					GameBots11::StartTree(Controller);
				}

				static FLogBudget Budget{ 15 };
				auto Weapon = Pawn->GetCurrentWeapon();
				auto PlayerState = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());

				if (Budget.Take())
				{
					LOG_INFO(LogBots, "Guards12: {} with {} is there: tree {} ({}), brain {}, inventory {}, holds {}, team {}, health {:.0f}.", Pawn->ClassPrivate->GetName(), Controller->ClassPrivate->GetName(),
						GameBots11::NameAt(Controller, "BehaviorTree"), bBrain ? "started by the game" : "started by us", GameBots11::NameAt(Controller, "BrainComponent"), GameBots11::NameAt(Controller, "Inventory"),
						Weapon ? Weapon->GetName() : "nothing", PlayerState ? (int)PlayerState->GetTeamIndex() : -1, Pawn->GetHealth());
				}
			}

			Now[Controller] = Guard;
		}

		for (auto& [Controller, Guard] : State.Guards)
		{
			if (Now.count(Controller))
				continue;

			// Only a body that is still there died; the others went away with their piece of the map.
			if (FishBots::IsLive(Guard.Pawn, Guard.PawnIndex) && Guard.Pawn->GetHealth() <= 0.f)
			{
				++State.Died;
				Fight11::DropGear(Controller, Guard.Place);
			}
		}

		State.Guards = std::move(Now);
	}

	inline void TickUnguarded()
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		float Time = FishBots::Now();

		if (!GameState)
			return;

		if (State.World != GetWorld())
		{
			State = FState{};
			State.World = GetWorld();
			UFortServerBotManagerAthena::GuardsAsked = 0;
		}

		if (Time < State.NextTick)
			return;

		State.NextTick = Time + 0.25f;
		auto Phase = GameState->GetGamePhase();

		if (Phase < EAthenaGamePhase::Aircraft)
			return;

		if (State.BusAt < 0.f)
			State.BusAt = Time;

		if (!State.bLooked && Time - State.BusAt > 2.f)
		{
			State.bLooked = true;
			LookForSpots();
			return;
		}

		Look(Time);

		if (Time - State.BusAt > GameMayAsk && Time >= State.NextSpawn && UFortServerBotManagerAthena::GuardsAsked <= State.Made + State.Refused)
			SpawnNear(Time);

		if (Time >= State.NextLog)
		{
			State.NextLog = Time + 30.f;
			LOG_INFO(LogBots, "Guards12: {} alive, {} asked for by the game's map, {} made by us, {} refused, {} died.", State.Guards.size(), (std::max)(0, UFortServerBotManagerAthena::GuardsAsked - State.Made - State.Refused), State.Made, State.Refused, State.Died);
		}
	}

	inline void Tick()
	{
		static int Failed = 0;

		if (Failed >= 3 || IsOff() || !GameBots11::IsActive() || !Globals::bStartedListening)
			return;

		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			++Failed;
			LOG_ERROR(LogBots, "Guards12: caught a crash at exe+0x{:x}{}.", __int64(Address) - __int64(GetModuleHandleW(0)), Failed >= 3 ? "; no more henchmen this time" : "");
		}
	}
}
