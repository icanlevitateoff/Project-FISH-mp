#pragma once

// 22.40 and up: standing on a lit campfire doesn't burn you (FISH, 25.30, 27 December). The game's own fire (Curie) has to
// stay off on the server, so the burn will be ours. What tells that a campfire is lit is only in its blueprint: for the first
// few that are used, write down its script and which of its own fields change.

#include "reboot.h"
#include "bytecodedump26.h"
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace Campfire26
{
	struct FWatched
	{
		AActor* Fire = nullptr;
		int Index = -1;
		int From = 0;
		std::vector<uint8> Before;
		ULONGLONG Until = 0;
	};

	inline std::vector<FWatched> Watched;

	inline void OnUse(AActor* Actor)
	{
		auto Class = Actor ? Actor->ClassPrivate : nullptr;

		if (!Class || ((UObject*)Class)->GetName().find("EnvCampFire") == std::string::npos)
			return;

		for (auto& Entry : Watched)
		{
			if (Entry.Fire == Actor && Entry.Index == Actor->InternalIndex)
			{
				Entry.Until = GetTickCount64() + 60000;
				LOG_INFO(LogDev, "Campfire: {} was used again.", Actor->GetName());
				return;
			}
		}

		if (Watched.size() >= 3)
			return;

		static auto NativeClass = FindObject<UStruct>(L"/Script/FortniteGame.BuildingGameplayActor");
		int From = NativeClass && Actor->IsA((UClass*)NativeClass) ? NativeClass->GetPropertiesSize() : 0;
		int Size = ((UStruct*)Class)->GetPropertiesSize();

		LOG_INFO(LogDev, "Campfire: {} was used, its own fields are 0x{:x} to 0x{:x}.", Actor->GetFullName(), From, Size);
		BytecodeDump26::DumpClass(Actor, true);

		if (!From || Size <= From || Size - From > 0x4000)
			return;

		auto Fields = (uint8*)Actor + From;
		Watched.push_back({ Actor, Actor->InternalIndex, From, std::vector<uint8>(Fields, Fields + (Size - From)), GetTickCount64() + 60000 });
	}

	// Once a second.
	inline void Tick()
	{
		static FLogBudget Budget{ 60 };

		for (auto& Entry : Watched)
		{
			if (GetTickCount64() > Entry.Until || GetObjectByIndex(Entry.Index) != Entry.Fire || Entry.Fire->IsActorBeingDestroyed())
				continue;

			auto Fields = (uint8*)Entry.Fire + Entry.From;
			std::string Changes;

			for (size_t i = 0; i < Entry.Before.size() && Changes.size() < 600; ++i)
			{
				if (Fields[i] != Entry.Before[i])
					Changes += std::format(" 0x{:x}: {:02x}>{:02x}", Entry.From + i, Entry.Before[i], Fields[i]);
			}

			if (Changes.empty())
				continue;

			memcpy(Entry.Before.data(), Fields, Entry.Before.size());

			if (Budget.Take())
			{
				LOG_INFO(LogDev, "Campfire: {} changed:{}", Entry.Fire->GetName(), Changes);
			}
		}
	}
}
