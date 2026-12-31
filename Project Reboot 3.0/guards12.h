#pragma once

// 12.00, 12.61 and 13.40: henchmen and bosses. The game keeps their places in its own map pieces (/Game/Athena/AI/MANG/), and its bot
// manager can make them with everything: body, gun, name and behaviour tree. In the test matches nobody ever asked it to, and Reboot's
// way (a plain match bot in their clothes) left them without a brain. So:
//   - Whoever asks for one now gets the manager's own (FortServerBotManagerAthena.cpp).
//   - The map's spawners (BP_MANG_Spawner) hold everything: which henchmen and bosses, and paths to patrol. On 12.61 none of its 11 ever
//     asked for one (31 December). They can be told to wait for a navmesh, which never reports ready here, so that is switched off.
//     Five seconds after the bus starts, each that made nobody is told to try (its TrySpawnAI).
//   - If still nobody asks within half a minute of the bus, their paths are filled from here, near players (or bots in a test).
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
	constexpr float KickAfter = 5.f;      // Seconds after the bus starts.
	constexpr float GameMayAsk = 30.f;    // The same.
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
		AActor* Path = nullptr; // It patrols this one.
		int PathIndex = -1;
	};

	struct FSpawner
	{
		AActor* Actor = nullptr;
		std::string Piece;
		FVector Place;
		std::vector<UObject*> Henchmen, Bosses;
		std::vector<AActor*> Paths;
	};

	struct FGuard
	{
		int Index = -1, PawnIndex = -1;
		AFortPlayerPawnAthena* Pawn = nullptr;
		FVector Place;
		float Since = 0.f;
		bool bReady = false;
		AActor* Path = nullptr;
		int PathIndex = -1;
	};

	struct FState
	{
		UObject* World = nullptr;
		bool bLooked = false;
		std::vector<FSpot> Spots;
		std::map<AController*, FGuard> Guards;
		std::map<UObject*, size_t> SpotOf; // by the body made there
		std::vector<std::pair<AActor*, int>> ToKick; // the spawners and their object index
		float NextKick = 0.f;
		bool bWoken = false;
		int WakeTries = 0;
		float NextWake = 0.f;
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

	inline std::string ReadName(UObject* Object, const char* Field)
	{
		int Offset = Object->GetOffset(Field, false);

		if (Offset == -1)
			return "?";

		FName Name{};
		memcpy(&Name, (uint8*)Object + Offset, AreNamesFourBytes() ? 4 : sizeof(FName));
		return Name.IsValid() ? Name.ToString() : "none";
	}

	inline std::vector<AActor*> FindSpawners()
	{
		std::vector<AActor*> Found;
		std::map<UObject*, bool> Classes;
		auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), FindObject<UClass>(L"/Script/Engine.Actor"));

		for (int i = 0; i < All.Num(); ++i)
		{
			auto Actor = All.at(i);

			if (!Actor || !Actor->ClassPrivate)
				continue;

			auto Class = (UObject*)Actor->ClassPrivate;
			auto Known = Classes.find(Class);

			if (Known == Classes.end())
				Known = Classes.emplace(Class, Class->GetName().starts_with("BP_MANG_Spawner")).first;

			if (Known->second)
				Found.push_back(Actor);
		}

		All.Free();
		return Found;
	}

	// Before the bus, so that they can still do it themselves. What they do is written down once, to read later why they don't.
	inline void WakeSpawners()
	{
		auto Spawners = FindSpawners();

		if (Spawners.empty())
			return;

		State.bWoken = true;

		for (auto Spawner : Spawners)
		{
			State.ToKick.push_back({ Spawner, Spawner->InternalIndex });
			std::string Text;

			for (auto Field : { "ShouldWaitForNavMeshBeforeSpawning", "UseDebugTriggerForSpawning", "SpawnBossAtThisPOI", "CheckCalendarEvent", "CalendarEventMustHaveThisAcivitySettingToSpawnHenchmen", "SpyLTM", "AllHenchmenDead" })
				Text += std::format(" {} {},", Field, Nav11::ReadBit(Spawner, Field));

			if (int Offset = Spawner->GetOffset("NumberOfAIWeAreAllowedToSpawn", false); Offset != -1)
				Text += std::format(" may make {},", Spawner->Get<int>(Offset));

			if (int Offset = Spawner->GetOffset("CalendarEventName", false); Offset != -1 && Spawner->Get<FString>(Offset).IsValid())
				Text += std::format(" event \"{}\",", Spawner->Get<FString>(Offset).ToString());

			LOG_INFO(LogBots, "Guards12: spawner {} in {}:{} faction {}, bot manager {}, chose {}.", Spawner->GetName(), GetPiece(Spawner), Text, ReadName(Spawner, "SpawnerFactionTag"),
				Nav11::Describe(Nav11::ReadObject(Spawner, "ServerBotManager")), Nav11::Describe(Nav11::ReadObject(Spawner, "ChosenBotData")));

			if (int Offset = Spawner->GetOffset("ShouldWaitForNavMeshBeforeSpawning", false); Offset != -1)
				Spawner->SetBitfieldValue(Offset, GetFieldMask(Spawner->GetProperty("ShouldWaitForNavMeshBeforeSpawning", false)), false);
		}

		if (!ArePropertiesObjects()) // The writer only knows classes from 12.10 on.
			BytecodeDump26::DumpClass(Spawners[0], true);
	}

	// One at a time. The game itself starts them when somebody walks into their trigger, or when they begin to play; neither happened in the tests.
	inline void KickSpawner(float Time)
	{
		auto [Spawner, Index] = State.ToKick.back();
		State.ToKick.pop_back();
		State.NextKick = Time + 1.f;

		if (!FishBots::IsLive(Spawner, Index))
			return;

		FishBots::FnCall Try(((UObject*)Spawner->ClassPrivate)->GetPathName() + ".TrySpawnAI");
		int Before = UFortServerBotManagerAthena::GuardsAsked;
		Try.Reset().Call(Spawner);

		LOG_INFO(LogBots, "Guards12: told {} to spawn (function {}, {} bytes of parameters): {} asked for at once, chose {}.", Spawner->GetName(), Try.IsValid() ? "found" : "missing", Try.Params.size(),
			UFortServerBotManagerAthena::GuardsAsked - Before, Nav11::Describe(Nav11::ReadObject(Spawner, "ChosenBotData")));
	}

	inline std::vector<UObject*> ReadTypes(AActor* Spawner, const char* Field, const std::map<UObject*, int>& Descriptions)
	{
		std::vector<UObject*> Types;
		int Offset = Spawner->GetOffset(Field, false);

		if (Offset == -1)
			return Types;

		auto& List = Spawner->Get<TArray<UObject*>>(Offset);

		if (List.Num() <= 0 || List.Num() > 100 || IsBadReadPtr(List.Data, List.Num() * 8))
			return Types;

		for (int i = 0; i < List.Num(); ++i)
		{
			if (Descriptions.count(((UObject**)List.Data)[i]))
				Types.push_back(((UObject**)List.Data)[i]);
		}

		return Types;
	}

	// Of the spawners at one place only the newest counts: 12.61 has two for the Agency, and Deadpool's yacht on top of the old one.
	inline int HowNew(const std::string& Piece) { return Piece.find("HDP") != std::string::npos ? 2 : Piece.ends_with("_FT") ? 1 : 0; }

	// "Apollo_POI_Agency_MANG_FT" has "BotData_MANG_POI_Agency" as its boss.
	inline UObject* FindBoss(const FSpawner& Spawner)
	{
		for (auto Boss : Spawner.Bosses)
		{
			auto Name = Boss->GetName();
			auto Start = Name.find("_POI_");
			auto Key = Start == std::string::npos ? "" : Name.substr(Start + 5);
			Key = Key.substr(0, Key.find('_'));

			if (!Key.empty() && Spawner.Piece.find(Key) != std::string::npos)
				return Boss;
		}

		return nullptr;
	}

	// One henchman for every second path, at most 10 for a spawner, and its boss. How many the game makes isn't known, this is a guess.
	inline void PlanPatrols()
	{
		auto Descriptions = ListDescriptions();
		std::vector<FSpawner> Spawners;

		for (auto Actor : FindSpawners())
		{
			FSpawner One{ Actor, GetPiece(Actor), Actor->GetActorLocation() };
			auto Faction = ReadName(Actor, "SpawnerFactionTag");
			auto Types = ReadTypes(Actor, Faction.find("Ego") != std::string::npos ? "HenchmanTypesEgo" : Faction.find("Alter") != std::string::npos ? "HenchmanTypesAlter" : "HenchmanTypesDefault", Descriptions);

			for (auto Type : Types)
				(Type->GetName().find("_POI_") != std::string::npos ? One.Bosses : One.Henchmen).push_back(Type);

			if (!Types.empty())
				Spawners.push_back(One);
		}

		std::vector<FSpawner> Kept;

		for (auto& One : Spawners)
		{
			bool bOld = std::any_of(Spawners.begin(), Spawners.end(), [&](const FSpawner& Other) { return Other.Actor != One.Actor && FishBots::Dist2D(Other.Place, One.Place) < 10000 && HowNew(Other.Piece) > HowNew(One.Piece); });

			if (bOld)
			{
				LOG_INFO(LogBots, "Guards12: {} is left out, there's a newer one at its place.", One.Piece);
				continue;
			}

			Kept.push_back(One);
		}

		auto GetStart = [](AActor* Path, FVector& Place, FRotator& Facing) {
			int Offset = Path->GetOffset("PatrolPoints", false);

			if (Offset == -1)
				return false;

			auto& Points = Path->Get<TArray<AActor*>>(Offset);

			for (int i = 0; i < Points.Num() && i < 100; ++i)
			{
				if (!Points.at(i))
					continue;

				Place = Points.at(i)->GetActorLocation();
				Facing = FRotator{};
				Facing.Yaw = Points.at(i)->GetActorRotation().Yaw;
				return true;
			}

			return false;
		};

		FVector Place;
		FRotator Facing;

		for (auto Path : Nav11::FindActors(L"/Script/FortniteGame.FortAthenaPatrolPath"))
		{
			if (!Path || !GetStart(Path, Place, Facing))
				continue;

			FSpawner* Nearest = nullptr;
			double Best = 20000;

			for (auto& One : Kept)
			{
				if (double Distance = FishBots::Dist2D(One.Place, Place); Distance < Best)
				{
					Best = Distance;
					Nearest = &One;
				}
			}

			if (Nearest)
				Nearest->Paths.push_back(Path);
		}

		for (auto& One : Kept)
		{
			for (size_t i = One.Paths.size(); i > 1; --i)
				std::swap(One.Paths[i - 1], One.Paths[(std::min)(i - 1, (size_t)FishBots::RandomRange(0.f, (float)i))]);

			// The boss gets a path of its own if one is named after it.
			std::stable_partition(One.Paths.begin(), One.Paths.end(), [](AActor* Path) { return Path->GetName().find("Boss") != std::string::npos; });
			auto Boss = FindBoss(One);
			size_t Henchmen = One.Henchmen.empty() ? 0 : (std::min)((size_t)10, (One.Paths.size() + 1) / 2), Wanted = (std::min)(One.Paths.size(), Henchmen + (Boss != nullptr));

			for (size_t i = 0; i < Wanted; ++i)
			{
				if (!GetStart(One.Paths[i], Place, Facing))
					continue;

				auto Data = Boss;

				if (i > 0 || !Boss)
				{
					float Dice = FishBots::RandomRange(0.f, 1.f);
					auto Kind = Dice < 0.35f ? "Pistol" : Dice < 0.65f ? "Assault" : Dice < 0.9f ? "SMG" : "Sniper"; // a guess
					Data = One.Henchmen[0];

					for (auto Type : One.Henchmen)
					{
						if (Type->GetName().find(Kind) != std::string::npos)
							Data = Type;
					}
				}

				State.Spots.push_back({ Data, Data->InternalIndex, Place, Facing, One.Piece, false, One.Paths[i], One.Paths[i]->InternalIndex });
			}

			LOG_INFO(LogBots, "Guards12: {}: {} paths, {} kinds of henchmen, boss {}, {} places to fill. First path {}.", One.Piece, One.Paths.size(), One.Henchmen.size(), Nav11::Describe(Boss), Wanted, One.Paths.empty() ? "none" : One.Paths[0]->GetName());
		}
	}

	inline void Patrol(AController* Controller, const FGuard& Guard)
	{
		static FishBots::FnCall Set("/Script/FortniteGame.FortAthenaNpcPatrollingComponent.SetPatrolPath");
		static FLogBudget Budget{ 5 };
		auto Part = Nav11::ReadObject(Controller, "CachedPatrollingComponent");
		bool bCan = Part && Set.IsValid() && FishBots::IsLive(Guard.Path, Guard.PathIndex);

		if (bCan)
			Set.Reset().Set<UObject*>("NewPatrolPath", Guard.Path).Call(Part);

		if (!Budget.Take())
			return;

		LOG_INFO(LogBots, "Guards12: {} {} (patrolling part {}, function {}, parameter {}).", Controller->GetName(), bCan ? "patrols " + Guard.Path->GetName() : "can't patrol", Nav11::Describe(Part), Set.IsValid(), Set.Offset("NewPatrolPath"));

		if (Part)
			OldBuilds::DumpFields(Part->ClassPrivate, { "" });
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

		for (size_t i = 0; i < State.Spots.size(); ++i)
		{
			auto& Spot = State.Spots[i];

			if (Spot.bDone || std::none_of(Watchers.begin(), Watchers.end(), [&](const FVector& At) { return FishBots::Dist2D(At, Spot.Place) < SpawnReach; }))
				continue;

			Spot.bDone = true;

			if (!FishBots::IsLive(Spot.Data, Spot.DataIndex))
				continue;

			auto Place = Spot.Place;
			Place.Z += 100; // Half a body above the ground.
			Spawn.Reset().Set("InSpawnLocation", Place).Set("InSpawnRotation", Spot.Facing).Set<UObject*>("InBotData", Spot.Data).Call(Manager);
			auto Pawn = Spawn.Get<AActor*>("ReturnValue", nullptr);

			if (Pawn)
				State.SpotOf[Pawn] = i;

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

				if (auto Spot = State.SpotOf.find(Pawn); Spot != State.SpotOf.end() && State.Spots[Spot->second].Path)
				{
					Guard.Path = State.Spots[Spot->second].Path;
					Guard.PathIndex = State.Spots[Spot->second].PathIndex;
					State.SpotOf.erase(Spot);
					Patrol(Controller, Guard);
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

		if (Phase >= EAthenaGamePhase::Warmup && !State.bWoken && State.WakeTries < 12 && Time >= State.NextWake)
		{
			State.NextWake = Time + 5.f;
			++State.WakeTries;
			WakeSpawners();
		}

		if (Phase < EAthenaGamePhase::Aircraft)
			return;

		if (State.BusAt < 0.f)
			State.BusAt = Time;

		if (!State.bLooked && Time - State.BusAt > 2.f)
		{
			State.bLooked = true;
			LookForSpots();
			PlanPatrols();
			return;
		}

		Look(Time);

		if (Time - State.BusAt > KickAfter && Time >= State.NextKick && !State.ToKick.empty() && (UFortServerBotManagerAthena::GuardsAsked == 0 || State.NextKick > 0.f))
			KickSpawner(Time);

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
