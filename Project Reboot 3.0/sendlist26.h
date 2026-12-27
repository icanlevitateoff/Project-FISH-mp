#pragma once

// 26.x: which actors the server looks at each frame to send to players. Asking the engine for every actor on the map each
// frame took up to 20 ms, two thirds of a frame, and nearly all of them had nothing to send. This keeps a short list per piece
// of map instead: the engine's own actor array of that piece, looked through again twice a second and whenever it grows.
// Off with -slowsending.

#include "reboot.h"
#include "Actor.h"
#include "destroyed26.h"
#include "UObjectArray.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace SendList26
{
	struct FActorArray { AActor** Data; int Num; int Max; }; // ULevel::Actors

	struct FEntry
	{
		AActor* Actor;
		int Slot; // in the level's actor array, which is cleared when the actor is destroyed
		int Index;
		int Every; // frames between two looks
	};

	struct FLevel
	{
		UObject* Object = nullptr;
		int ObjectIndex = -1;
		std::vector<FEntry> Entries;
		int Seen = 0; // how much of the actor array has been looked at
		int NextRefresh = 0;
		int LastUsed = 0;
	};

	inline bool Read(const void* From, void* To, size_t Size)
	{
		__try
		{
			memcpy(To, From, Size);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// ULevel::Actors isn't a reflected property. It is the array in the level whose entries all belong to that level.
	inline int FindActorsOffset(UObject* Level)
	{
		for (int Offset = 0x28; Offset < 0x200; Offset += 8)
		{
			FActorArray Array{};

			if (!Read((uint8*)Level + Offset, &Array, sizeof(Array)) || !Array.Data || Array.Num < 20 || Array.Num > Array.Max || Array.Max > 2000000 || ((uint64)Array.Data & 7))
				continue;

			int Good = 0, Bad = 0;

			for (int i = 0; i < Array.Num && i < 500 && Bad < 20; ++i)
			{
				UObject* Object = nullptr;
				int Index = -1;
				UObject* Outer = nullptr;

				if (!Read(Array.Data + i, &Object, sizeof(Object)))
					++Bad;
				else if (Object)
				{
					static auto ActorClass = AActor::StaticClass();
					bool bReadable = Read(&Object->InternalIndex, &Index, sizeof(Index)) && Read(&Object->OuterPrivate, &Outer, sizeof(Outer));

					if (bReadable && Index > 0 && GetObjectByIndex(Index) == Object && Outer == Level && Object->IsA(ActorClass))
						++Good;
					else
						++Bad;
				}
			}

			if (Good >= 10 && Bad * 20 < Good)
				return Offset;
		}

		return -1;
	}

	inline int ActorsOffset = -1; // set by Collect, -1 until found

	// What can't change from one moment to the next. The rest is checked whenever the actor's turn comes.
	inline bool CanEverSend(AActor* Actor, UNetDriver* Driver)
	{
		static int RemoteRoleOffset = Actor->GetOffset("RemoteRole");

		if (!Actor->DoesReplicate() || Actor->Get<uint8>(RemoteRoleOffset) == 0 || Actor->GetNetDriverName() != Driver->GetNetDriverName())
			return false;

		// World partition HLOD proxies are built on each side and never replicate.
		static std::unordered_map<UObject*, bool> IsHLODClass;
		auto Class = (UObject*)Actor->ClassPrivate;
		auto Found = IsHLODClass.find(Class);

		if (Found == IsHLODClass.end())
			Found = IsHLODClass.emplace(Class, Class && Class->GetName().find("HLOD") != std::string::npos).first;

		return !Found->second;
	}

	inline void Add(FLevel& Level, const FActorArray& Actors, int From, UNetDriver* Driver)
	{
		for (int i = From; i < Actors.Num; ++i)
		{
			auto Actor = Actors.Data[i];

			if (!Actor || !CanEverSend(Actor, Driver))
				continue;

			// Actors that ask for few updates (buildings, trees, chests) get their turn every few frames, spread evenly, or at
			// once after a ForceNetUpdate of ours. Never less often than every 5th frame, so doors and damage stay prompt.
			float Frequency = Actor->GetNetUpdateFrequency();
			Level.Entries.push_back({ Actor, i, Actor->InternalIndex, Frequency <= 6.f ? 5 : Frequency < 30.f ? (int)(30.f / Frequency) : 1 });
		}

		Level.Seen = Actors.Num;
	}

	// The actors whose turn it is, from the pieces of map that players have on screen. False if this can't be used.
	inline bool Collect(UNetDriver* Driver, const std::vector<Destroyed26::FShownCheck>& Shown, std::vector<AActor*>& Out)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-slowsending") != std::string::npos;
		static int Tries = 0, Frame = 0;
		static std::unordered_map<UObject*, FLevel> Levels;
		static int LevelsOffset = GetWorld()->GetOffset("Levels", false);
		static int PersistentOffset = GetWorld()->GetOffset("PersistentLevel", false);

		if (bOff || !Destroyed26::IsProven() || // it needs the right list of what players have on screen
			 LevelsOffset == -1 || PersistentOffset == -1)
			return false;

		auto Persistent = GetWorld()->Get<UObject*>(PersistentOffset);

		if (ActorsOffset == -1)
		{
			if (!Persistent || Tries >= 20)
				return false;

			ActorsOffset = FindActorsOffset(Persistent);

			if (ActorsOffset != -1 || ++Tries == 20)
				LOG_INFO(LogDev, "Sending: a level's actors are at 0x{:x}{}.", ActorsOffset, ActorsOffset == -1 ? ", using the slow way" : "");

			if (ActorsOffset == -1)
				return false;
		}

		++Frame;
		auto& WorldLevels = GetWorld()->Get<TArray<UObject*>>(LevelsOffset);

		for (int i = 0; i < WorldLevels.Num(); ++i)
		{
			auto Object = WorldLevels.at(i);

			if (!Object)
				continue;

			if (Object != Persistent)
			{
				auto Package = (UObject*)Object->GetOutermost();
				auto Name = Package ? (uint32)Package->NamePrivate.ComparisonIndex.Value : 0;

				if (Package && std::none_of(Shown.begin(), Shown.end(), [&](auto& Check) { return Check.Shown.contains(Name); }))
					continue;
			}

			auto& Level = Levels[Object];
			auto& Actors = *(FActorArray*)((uint8*)Object + ActorsOffset);

			if (Level.Object != Object || Level.ObjectIndex != Object->InternalIndex || Actors.Num < Level.Seen || Frame >= Level.NextRefresh)
			{
				Level.Object = Object;
				Level.ObjectIndex = Object->InternalIndex;
				Level.Entries.clear();
				Level.NextRefresh = Frame + 15 + Object->InternalIndex % 5; // not all in the same frame
				Add(Level, Actors, 0, Driver);
			}
			else if (Actors.Num > Level.Seen)
				Add(Level, Actors, Level.Seen, Driver);

			Level.LastUsed = Frame;

			for (auto& Entry : Level.Entries)
			{
				if (Entry.Every > 1 && (Frame + Entry.Index) % Entry.Every != 0 && (AActor::ForcedUpdates.empty() || !AActor::ForcedUpdates.contains(Entry.Actor)))
					continue;

				// The array moves up when destroyed actors are cleared out. Then look through it again next frame.
				if (Entry.Slot >= Actors.Num || Actors.Data[Entry.Slot] != Entry.Actor)
				{
					Level.NextRefresh = 0;
					continue;
				}

				Out.push_back(Entry.Actor);
			}
		}

		if (Frame % 300 == 0)
			std::erase_if(Levels, [&](auto& Pair) { return Frame - Pair.second.LastUsed > 300; });

		return true;
	}
}
