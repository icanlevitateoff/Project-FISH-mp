#pragma once

// 26.x: the server only has the map around "streaming sources". The game's own source for a player belongs to the
// client, so at Brutal Bastion (01:19 run, 2026-12-23) the server had no floor where the player stood, corrected them
// several times a second, and their client kept unloading and reloading that piece of map. Give every player's character
// a source of its own on the server, as the bots have.

#include "reboot.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include <map>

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

	// Once a second for every player who is still in.
	inline void Tick(UObject* Controller, AActor* Pawn, float Time)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noplayerstreaming") != std::string::npos;
		static std::map<int, FSource> Sources;

		if (bOff || Fortnite_Version < 26 || !Controller || !Pawn)
			return;

		auto& Source = Sources[Controller->InternalIndex];

		if (Source.PawnIndex != Pawn->InternalIndex)
		{
			Source = FSource();
			Source.PawnIndex = Pawn->InternalIndex;
			Source.Component = FishBots::Stuck::AddStreamingSource(Pawn);
			Source.ComponentIndex = Source.Component ? Source.Component->InternalIndex : -1;
			Source.Since = Time;

			static int PriorityOffset = Source.Component ? Source.Component->GetOffset("Priority", false) : -1;

			if (Source.Component && PriorityOffset != -1)
				Source.Component->Get<uint8>(PriorityOffset) = 0; // the highest

			LOG_INFO(LogDev, "Map: loading around {}: {}, {} levels loaded.", Pawn->GetName(), Source.Component ? "on" : "NOT possible", CountLevels());
		}

		static auto CompletedFn = FindObject<UFunction>(L"/Script/Engine.WorldPartitionStreamingSourceComponent.IsStreamingCompleted");

		if (!Source.Component || !CompletedFn || !FishBots::IsLive(Source.Component, Source.ComponentIndex))
			return;

		bool bLoaded = true;
		Source.Component->ProcessEvent(CompletedFn, &bLoaded);

		if (bLoaded == Source.bLoaded)
			return;

		static int Logged = 0;
		auto Location = Pawn->GetActorLocation();

		if (Logged++ < 200)
			LOG_INFO(LogDev, "Map: around {} at {:.0f} {:.0f} {:.0f}: {} after {:.0f} s, {} levels loaded.", Pawn->GetName(), (double)Location.X, (double)Location.Y, (double)Location.Z,
				bLoaded ? "loaded" : "still loading", Time - Source.Since, CountLevels());

		Source.bLoaded = bLoaded;
		Source.Since = Time;
	}
}
