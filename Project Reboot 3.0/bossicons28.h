#pragma once

// 28.00: the icons of the five bosses on the map. The game keeps a list of "special actors" in its game state and draws an icon for each
// of them on every player's map. A boss's own component should put it on that list, but its server part isn't in this exe, so this does.
// The icons are there from the start of the match, at the boss's place. Once the boss has come, the icon follows it, and it goes away
// when the boss dies.
// Log lines start with "Boss icons:". (-nobossicons turns it off, -nocharacters too.)

#include "reboot.h"
#include "bosses28.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "KismetStringLibrary.h"
#include <cstring>
#include <string>

namespace BossIcons28
{
	// The places' own positions, from a match's log ("Characters: ... is for Athena.AI.SpawnLocation.Paprika.Boss..."). The places stream
	// in around the players, so the game doesn't know them at the start.
	struct FIcon
	{
		const wchar_t* IDText;
		std::string Name;
		FVector At;
		AActor* Point = nullptr; // stands at the place
		AActor* Shown = nullptr; // whom the icon belongs to now, only compared
		int ShownIndex = -1;
		bool bGone = false;
		bool bChecked = false;
		ULONGLONG AddedAt = 0;
		int Failures = 0;
		uint32 ID = 0;
	};

	inline FIcon Icons[] = {
		{ L"PaprikaBoss_MadameMoth", "MadameMoth", FVector(14080, 45824, 5248) },
		{ L"PaprikaBoss_BengalBasher", "BengalBasher", FVector(76288, -9728, 3648) },
		{ L"PaprikaBoss_DiamondHeart", "DiamondHeart", FVector(15317, 101562, 11236) },
		{ L"PaprikaBoss_ZebraScramble", "ZebraScramble", FVector(-75008, -77952, 3584) },
		{ L"PaprikaBoss_CeremonialGuard", "CeremonialGuard", FVector(-45862, -11224, 3584) },
	};

	// FSpecialActorSpawnData and AFortSpecialActorReplicationInfo, as the exe uses them.
	constexpr int DataSize = 0x3E8, ListOffset = 0x398, EntrySize = 0x250, EntryID = 0xC, EntryLocation = 0x40;

	using DataFn = void* (*)(void* Data);
	using CopyBrushFn = void* (*)(void* To, const void* From);
	using AddFn = int (*)(AActor* List, void* Data);
	using RemoveFn = void (*)(AActor* List, uint32 ID);

	inline DataFn InitData = nullptr, FreeData = nullptr;
	inline CopyBrushFn CopyBrush = nullptr;
	inline AddFn Add = nullptr;
	inline RemoveFn Remove = nullptr;

	template <typename T, size_t N>
	inline bool Find(T& Function, uint64 Rva, const uint8 (&Expected)[N])
	{
		auto Address = RvaOnBuild(28.00, Rva);

		if (!Address || memcmp((void*)Address, Expected, N))
			return false;

		Function = (T)Address;
		return true;
	}

	inline bool FindFunctions()
	{
		return Find(Add, 0x8F125B0, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48 }) && Find(Remove, 0x8F26370, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x89, 0x54, 0x24 })
			&& Find(InitData, 0x8F0FCFC, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74 }) && Find(FreeData, 0x842603C, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B })
			&& Find(CopyBrush, 0x16DF1E0, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83 });
	}

	// The list that goes to the players. Our game mode may never have made one.
	inline AActor* GetList(AActor* GameState)
	{
		static int Offset = GameState->GetOffset("SpecialActorData", false);

		if (Offset == -1)
			return nullptr;

		auto& List = GameState->Get<AActor*>(Offset);

		if (!List)
		{
			static auto ListClass = FindObject<UClass>(L"/Script/FortniteGame.FortSpecialActorReplicationInfo");
			static int Tries = 0;

			if (!ListClass || ++Tries > 3)
				return nullptr;

			List = GetWorld()->SpawnActor<AActor>(ListClass, FVector(), FQuat(), FVector(1, 1, 1), CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
			LOG_INFO(LogDev, "Boss icons: the game had no list of special actors, {}.", List ? "so we made one" : "and we couldn't make one");
		}

		return List;
	}

	inline uint8* FindEntry(AActor* List, uint32 ID)
	{
		auto& Entries = List->Get<TArray<uint8>>(ListOffset);

		for (int i = 0; Entries.Data && i < Entries.Num() && i < 1000; ++i)
		{
			auto Entry = (uint8*)Entries.Data + (size_t)i * EntrySize;

			if (*(uint32*)(Entry + EntryID) == ID)
				return Entry;
		}

		return nullptr;
	}

	// The bosses' component, with the icon and how it's drawn.
	inline UObject* GetComponent()
	{
		static UObject* Component = nullptr;
		static bool bLooked = false;

		if (bLooked)
			return Component;

		bLooked = true;
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		auto Class = LoadObject<UClass>(std::string("/PaprikaBosses/SpecialActor/PaprikaBossSpecialActorComponent.PaprikaBossSpecialActorComponent_C"), BlueprintClass);

		if (!Class)
		{
			LOG_WARN(LogDev, "Boss icons: can't load the bosses' component, so there are no icons.");
			return nullptr;
		}

		((UObject*)Class)->AddToRoot();
		Component = Class->CreateDefaultObject();

		if (!Component)
			return nullptr;

		int Resource = FindOffsetStruct("/Script/SlateCore.SlateBrush", "ResourceObject", false);

		for (auto Brush : { "SpecialActorMinimapIconBrush", "SpecialActorFullScreenMapIconBrush", "SpecialActorCompassIconBrush" })
		{
			int Offset = Component->GetOffset(Brush, false);
			auto Picture = Offset != -1 && Resource != -1 ? Component->Get<UObject*>(Offset + Resource) : nullptr;
			LOG_INFO(LogDev, "Boss icons: {} is {}.", Brush, Picture ? Picture->GetPathName() : "empty");
		}

		return Component;
	}

	inline int Show(AActor* List, UObject* Component, uint32 ID, AActor* Actor)
	{
		static auto bCompassMask = GetFieldMask(Component->GetProperty("bUseCompassIcon")), bDistanceMask = GetFieldMask(Component->GetProperty("bDrawCompassDistanceText")),
			bStormMask = GetFieldMask(Component->GetProperty("bDrawMapIconUnderStorm"));
		alignas(16) uint8 Data[DataSize + 0x40]{};
		auto Theirs = (const uint8*)Component;

		InitData(Data);
		*(AActor**)Data = Actor;
		*(uint32*)(Data + 0x8) = ID;
		*(uint32*)(Data + 0xC) = *(uint32*)(Theirs + 0xA0); // SpecialActorTag

		CopyBrush(Data + 0x20, Theirs + 0xB0); // minimap
		memcpy(Data + 0xE0, Theirs + 0x170, 16);
		CopyBrush(Data + 0xF0, Theirs + 0x180); // the full map
		memcpy(Data + 0x1B0, Theirs + 0x240, 16);
		CopyBrush(Data + 0x1C0, Theirs + 0x260); // compass
		memcpy(Data + 0x280, Theirs + 0x320, 16);

		Data[0x290] = Component->ReadBitfieldValue("bUseCompassIcon", bCompassMask);
		Data[0x291] = Component->ReadBitfieldValue("bDrawCompassDistanceText", bDistanceMask);
		Data[0x298] = Theirs[0x350]; // RenderOnMapDuringPhases
		Data[0x2BC] = Component->ReadBitfieldValue("bDrawMapIconUnderStorm", bStormMask);
		memcpy(Data + 0x3B0, Theirs + 0x334, 0x1C); // ElevationArrowData
		*(int*)(Data + 0x3E0) = *(int*)(Theirs + 0x484); // Priority

		int Index = Add(List, Data);
		FreeData(Data);
		return Index;
	}

	// The boss itself, if it's here.
	inline AActor* GetBoss(const std::string& Name)
	{
		for (auto& Boss : Bosses28::Bosses)
		{
			auto Item = Boss.Medallion == Name ? GetItemByIndex(Boss.Index) : nullptr;

			if (Item && Item->Object && Item->SerialNumber == Boss.Serial && !((AActor*)Item->Object)->IsActorBeingDestroyed())
				return (AActor*)Item->Object;
		}

		return nullptr;
	}

	inline void TickUnguarded()
	{
		static auto PointClass = FindObject<UClass>(L"/Script/Engine.TargetPoint"); // an empty actor
		static bool bFound = FindFunctions(), bSaid = false;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !GameState->GetCurrentPlaylist() || Bosses28::Spawners.empty())
			return;

		auto List = bFound && PointClass ? GetList(GameState) : nullptr;
		auto Component = List ? GetComponent() : nullptr;

		if (!Component)
		{
			if (!bSaid)
				LOG_WARN(LogDev, "Boss icons: off, functions {}, list {}.", bFound, List != nullptr);

			bSaid = true;
			return;
		}

		for (auto& Icon : Icons)
		{
			if (Icon.bGone || Icon.Failures >= 3)
				continue;

			if (!Icon.ID)
				Icon.ID = UKismetStringLibrary::Conv_StringToName(Icon.IDText).ComparisonIndex.Value;

			auto ID = Icon.ID;

			if (Bosses28::Dead.contains(Icon.Name))
			{
				Icon.bGone = true;
				Remove(List, ID);
				LOG_INFO(LogDev, "Boss icons: {} is dead, its icon is gone.", Icon.Name);
				continue;
			}

			if (!Icon.Point)
			{
				Icon.Point = GetWorld()->SpawnActor<AActor>(PointClass, Icon.At, FQuat(), FVector(1, 1, 1), CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));

				if (!Icon.Point)
				{
					++Icon.Failures;
					continue;
				}
			}

			auto Boss = GetBoss(Icon.Name);
			auto Actor = Boss ? Boss : Icon.Point; // the game drops an entry by itself when its actor is destroyed
			auto Entry = FindEntry(List, ID);

			if (Entry && Icon.Shown == Actor && Icon.ShownIndex == Actor->InternalIndex)
			{
				if (!Icon.bChecked && GetTickCount64() - Icon.AddedAt > 5000)
				{
					Icon.bChecked = true;
					auto& Sent = *(FVector*)(Entry + EntryLocation);
					LOG_INFO(LogDev, "Boss icons: {} is sent as {:.0f} {:.0f} {:.0f}.", Icon.Name, (double)Sent.X, (double)Sent.Y, (double)Sent.Z);
				}

				continue;
			}

			if (Entry)
				Remove(List, ID);

			int Index = Show(List, Component, ID, Actor);

			if (Index == -1)
				++Icon.Failures;

			Icon.Shown = Actor;
			Icon.ShownIndex = Actor->InternalIndex;
			Icon.AddedAt = GetTickCount64();
			Icon.bChecked = false;
			LOG_INFO(LogDev, "Boss icons: {} is on the map {} (entry {}).", Icon.Name, Boss ? "and followed" : "at its place", Index);
		}
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;
		static bool bOff = std::string(GetCommandLineA()).find("-nobossicons") != std::string::npos || std::string(GetCommandLineA()).find("-nocharacters") != std::string::npos;
		void* Address = nullptr;

		if (!Is2800() || bOff || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Boss icons: caught a crash at 0x{:x}, so they're off now.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
