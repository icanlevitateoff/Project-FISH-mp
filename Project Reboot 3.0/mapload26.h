#pragma once

// 26.x: the server only has the map around "streaming sources". The game's own source for a player belongs to the
// client, so at Brutal Bastion (01:19 run, 2026-12-23) the server had no floor where the player stood, corrected them
// several times a second, and their client kept unloading and reloading that piece of map. Give every player's character
// a source of its own on the server, as the bots have.

#include "reboot.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <string>

namespace MapLoad26
{
	struct FSource
	{
		int PawnIndex = -1;
		UObject* Component = nullptr;
		int ComponentIndex = -1;
		bool bLoaded = true;
		float Since = 0.f;
	};

	inline int CountLevels()
	{
		static int LevelsOffset = GetWorld()->GetOffset("Levels", false);
		return LevelsOffset == -1 ? -1 : GetWorld()->Get<TArray<UObject*>>(LevelsOffset).Num();
	}

	// By default the source loads as far as the map's own grid says, and the client seems to load further than that. Reach further
	// on the server, so that the ground is there before the player is.
	inline bool Widen(UObject* Component, float Scale)
	{
		static auto ShapeStruct = FindObject<UStruct>(L"/Script/Engine.StreamingSourceShape");
		static int GridOffset = FindOffsetStruct("/Script/Engine.StreamingSourceShape", "bUseGridLoadingRange", false);
		static int RadiusOffset = FindOffsetStruct("/Script/Engine.StreamingSourceShape", "Radius", false);
		static int ScaleOffset = FindOffsetStruct("/Script/Engine.StreamingSourceShape", "LoadingRangeScale", false);
		static int AngleOffset = FindOffsetStruct("/Script/Engine.StreamingSourceShape", "SectorAngle", false);
		int ShapesOffset = Component->GetOffset("Shapes", false);

		if (!ShapeStruct || GridOffset == -1 || ScaleOffset == -1 || ShapesOffset == -1)
			return false;

		auto& Shapes = Component->Get<TArray<uint8>>(ShapesOffset);

		if (Shapes.Data)
			return false;

		int Size = ShapeStruct->GetPropertiesSize();
		auto Shape = (uint8*)FMemory::Realloc(nullptr, Size, 0);

		if (!Shape)
			return false;

		memset(Shape, 0, Size);
		Shape[GridOffset] = 1;
		*(float*)(Shape + ScaleOffset) = Scale;

		if (RadiusOffset != -1)
			*(float*)(Shape + RadiusOffset) = 10000.f;

		if (AngleOffset != -1)
			*(float*)(Shape + AngleOffset) = 360.f;

		Shapes.Data = Shape;
		Shapes.ArrayNum = Shapes.ArrayMax = 1;
		return true;
	}

	// What the server itself has of a map cell.
	inline std::string DescribeCell(const FName& Package)
	{
		static int StreamingOffset = GetWorld()->GetOffset("StreamingLevels", false);

		if (StreamingOffset == -1)
			return "unknown";

		auto& List = GetWorld()->Get<TArray<UObject*>>(StreamingOffset);

		for (int i = 0; i < List.Num(); ++i)
		{
			auto Streaming = List.at(i);

			if (!Streaming)
				continue;

			static int LoadedOffset = Streaming->GetOffset("LoadedLevel", false);
			static int NameOffset = Streaming->GetOffset("PackageNameToLoad", false);
			auto Level = LoadedOffset != -1 ? Streaming->Get<UObject*>(LoadedOffset) : nullptr;

			if (Level && Level->GetOutermost() && ((UObject*)Level->GetOutermost())->NamePrivate.ComparisonIndex.Value == Package.ComparisonIndex.Value)
			{
				static int VisibleOffset = Level->GetOffset("bIsVisible", false);
				return VisibleOffset == -1 ? "loaded" : Level->ReadBitfieldValue(VisibleOffset, GetFieldMask(Level->GetProperty("bIsVisible", false))) ? "shown" : "loaded, not shown";
			}

			if (!Level && NameOffset != -1 && Streaming->Get<FName>(NameOffset).ComparisonIndex.Value == Package.ComparisonIndex.Value)
				return "listed, not loaded";
		}

		return "not there";
	}

	// Cells that a client has hidden since destroyed26.h last looked.
	inline std::unordered_set<uint32> HiddenCells;

	// Map cells that a client shows again after hiding them (trees vanishing in front of the player), and whether the server
	// has them. Called for every ProcessEvent.
	inline void WatchVisibility(UObject* Object, UFunction* Function, void* Parameters)
	{
		static auto OneFn = FindObject<UFunction>(L"/Script/Engine.PlayerController.ServerUpdateLevelVisibility");
		static auto ManyFn = FindObject<UFunction>(L"/Script/Engine.PlayerController.ServerUpdateMultipleLevelsVisibility");

		if (!HasServerFixes() || !Parameters || !Function || (Function != OneFn && Function != ManyFn))
			return;

		static auto InfoStruct = FindObject<UStruct>(L"/Script/Engine.UpdateLevelVisibilityLevelInfo");
		static int PackageOffset = FindOffsetStruct("/Script/Engine.UpdateLevelVisibilityLevelInfo", "PackageName", false);
		static int VisibleOffset = FindOffsetStruct("/Script/Engine.UpdateLevelVisibilityLevelInfo", "bIsVisible", false);
		static auto VisibleProperty = InfoStruct ? InfoStruct->GetPropertyFunc("bIsVisible", false) : nullptr;
		static auto VisibleMask = VisibleProperty ? GetFieldMask(VisibleProperty) : 0;

		if (!InfoStruct || PackageOffset == -1 || VisibleOffset == -1 || !VisibleProperty)
			return;

		int Size = InfoStruct->GetPropertiesSize();
		auto Data = (uint8*)Parameters;
		int Count = 1;

		if (Function == ManyFn)
		{
			auto& List = *(TArray<uint8>*)Parameters;
			Data = List.Data;
			Count = List.ArrayNum;
		}

		struct FCell { bool bShown = false; int Changes = 0; ULONGLONG Last = 0; };
		static std::unordered_map<uint32, FCell> Cells;
		static FLogBudget Budget{ 60 };
		auto Time = GetTickCount64();

		for (int i = 0; Data && i < Count && i < 500; ++i)
		{
			auto Info = Data + i * Size;
			auto& Package = *(FName*)(Info + PackageOffset);
			bool bShown = (Info[VisibleOffset] & VisibleMask) != 0;
			auto& Cell = Cells[Package.ComparisonIndex.Value];

			if (!bShown)
				HiddenCells.insert(Package.ComparisonIndex.Value);

			if (Cell.Changes && Cell.bShown == bShown)
				continue; // only repeated

			auto Since = Cell.Last ? Time - Cell.Last : 0;
			Cell.bShown = bShown;
			Cell.Last = Time;

			if (++Cell.Changes < 3 || Since > 20000 || !Budget.Take())
				continue;

			static int PawnOffset = Object->GetOffset("Pawn", false);
			auto Pawn = PawnOffset != -1 ? Object->Get<AActor*>(PawnOffset) : nullptr;
			auto Location = Pawn ? Pawn->GetActorLocation() : FVector();

			LOG_INFO(LogDev, "Map: the client {} {} again after {} ms (change {}), on the server it is {}; the player is at {:.0f} {:.0f} {:.0f}.", bShown ? "shows" : "hides",
				FName(Package.ComparisonIndex.Value).ToString(), Since, Cell.Changes, DescribeCell(Package), (double)Location.X, (double)Location.Y, (double)Location.Z);
		}
	}

	// A player used something that the server can't find (24.40: chests and fruit boxes in one spot). What does it have there?
	inline void LogSurroundings(AActor* Pawn)
	{
		static FLogBudget Budget{ 10 };
		static auto BuildingClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingActor");
		static auto ContainerClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingContainer");

		if (!Pawn || !BuildingClass || !Budget.Take())
			return;

		auto At = Pawn->GetActorLocation();
		auto Buildings = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BuildingClass);
		int Near = 0;
		std::string Containers;

		for (int i = 0; i < Buildings.Num(); ++i)
		{
			auto Building = Buildings.at(i);

			if (!Building)
				continue;

			auto Where = Building->GetActorLocation();

			if (std::abs((double)Where.X - At.X) > 1000 || std::abs((double)Where.Y - At.Y) > 1000 || std::abs((double)Where.Z - At.Z) > 1000)
				continue;

			++Near;

			if (ContainerClass && Building->IsA(ContainerClass) && Containers.size() < 600)
				Containers += " " + Building->GetName();
		}

		LOG_INFO(LogDev, "Map: used something unknown at {:.0f} {:.0f} {:.0f}: {} pieces of building within 10 m of {}, {} levels loaded, containers:{}.", (double)At.X, (double)At.Y, (double)At.Z,
			Near, Buildings.Num(), CountLevels(), Containers.empty() ? " none" : Containers);
		Buildings.Free();
	}

	// Once a second for every player who is still in.
	inline void Tick(UObject* Controller, AActor* Pawn, float Time)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noplayerstreaming") != std::string::npos;
		static std::map<int, FSource> Sources;

		if (bOff || !HasServerFixes() || !Controller || !Pawn)
			return;

		auto& Source = Sources[Controller->InternalIndex];

		bool bLost = Source.Component && !FishBots::IsLive(Source.Component, Source.ComponentIndex);

		if (bLost)
		{
			LOG_WARN(LogDev, "Map: {} lost its loading source, it gets a new one.", Pawn->GetName());
		}

		if (Source.PawnIndex != Pawn->InternalIndex || bLost)
		{
			Source = FSource();
			Source.PawnIndex = Pawn->InternalIndex;
			Source.Component = FishBots::Stuck::AddStreamingSource(Pawn);
			Source.ComponentIndex = Source.Component ? Source.Component->InternalIndex : -1;
			Source.Since = Time;

			static int PriorityOffset = Source.Component ? Source.Component->GetOffset("Priority", false) : -1;

			if (Source.Component && PriorityOffset != -1)
				Source.Component->Get<uint8>(PriorityOffset) = 0; // the highest

			bool bWide = Source.Component && Widen(Source.Component, 1.5f);
			LOG_INFO(LogDev, "Map: loading around {}: {}{}, {} levels loaded.", Pawn->GetName(), Source.Component ? "on" : "NOT possible", bWide ? ", 1.5 times as far as usual" : "", CountLevels());
		}

		static auto CompletedFn = FindObject<UFunction>(L"/Script/Engine.WorldPartitionStreamingSourceComponent.IsStreamingCompleted");

		if (!Source.Component || !CompletedFn || !FishBots::IsLive(Source.Component, Source.ComponentIndex))
			return;

		bool bLoaded = true;
		Source.Component->ProcessEvent(CompletedFn, &bLoaded);

		static int Logged = 0;
		auto Location = Pawn->GetActorLocation();

		if (bLoaded == Source.bLoaded)
		{
			// 24.40 (01:45 run, 27 December): silent for the last three minutes, while a spot the player went to was missing here.
			static float NextLog = 0.f;
			static FLogBudget Budget{ 120 };

			if (Time >= NextLog && Budget.Take())
			{
				NextLog = Time + 15.f;
				LOG_INFO(LogDev, "Map: {} at {:.0f} {:.0f} {:.0f}: still {}, {} levels loaded.", Pawn->GetName(), (double)Location.X, (double)Location.Y, (double)Location.Z,
					bLoaded ? "loaded" : "loading", CountLevels());
			}

			return;
		}

		if (Logged++ < 200)
			LOG_INFO(LogDev, "Map: around {} at {:.0f} {:.0f} {:.0f}: {} after {:.0f} s, {} levels loaded.", Pawn->GetName(), (double)Location.X, (double)Location.Y, (double)Location.Z,
				bLoaded ? "loaded" : "still loading", Time - Source.Since, CountLevels());

		Source.bLoaded = bLoaded;
		Source.Since = Time;
	}
}
