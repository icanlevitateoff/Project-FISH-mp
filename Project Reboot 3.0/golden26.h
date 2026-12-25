#pragma once

// 26.30, server: hot spots, the named places in gold on the map with loot drones above them. The map brings the drones by itself, but
// the blueprint that should tell the players which places they are never does on our server. So look which named place each of the
// drones' spawners is at, and put its tag in the game state. The blueprint's script goes to %TEMP%/FishMP/bytecode, to find out what
// it waits for. (-nohotspots turns it off.)

#include "reboot.h"
#include "bytecodedump26.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace Golden26
{
	constexpr size_t MostPlaces = 4;
	constexpr double MostDistance = 25000; // from the middle of a named place

	inline std::vector<std::string> Places; // tags of the ones shown in gold

	inline int GetTagSize()
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		int Size = TagStruct ? TagStruct->GetPropertiesSize() : 0;
		return Size >= 4 && Size <= (int)sizeof(FName) ? Size : 0;
	}

	inline std::vector<std::string> ReadTags(const void* Container) // it starts with its tags
	{
		std::vector<std::string> Result;
		auto& Tags = *(TArray<uint8>*)Container;
		int TagSize = GetTagSize();

		for (int i = 0; TagSize && Tags.Data && i < Tags.Num() && i < 32; ++i)
		{
			FName Tag{};
			memcpy(&Tag, Tags.Data + (size_t)i * TagSize, TagSize);
			Result.push_back(Tag.ToString());
		}

		return Result;
	}

	inline AActor* GetManager()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortPoiManager");
		static AActor* Manager = nullptr;

		if (!Manager && Class)
		{
			auto Found = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
			Manager = Found.Num() > 0 ? Found.at(0) : nullptr;
			Found.Free();
		}

		return Manager;
	}

	inline TArray<AActor*> GetVolumes()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortPoiVolume");
		return Class ? UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class) : TArray<AActor*>();
	}

	// The tag of the named place there: from the game's own grid of them, or else from the closest one.
	inline std::string FindPlace(const FVector& At, std::string& How)
	{
		static FishBots::FnCall FromGrid("/Script/FortniteGame.FortPoiManager.GetPoiGridTagsForLocation");
		const std::string Start = "Athena.Location.POI.";
		auto IsPlace = [&](const std::string& Tag) { return Tag.starts_with(Start) && Tag != Start + "Golden"; };
		int Offset = FromGrid.Offset("ReturnValue");
		std::string All;

		if (auto Manager = GetManager(); Manager && Offset != -1 && FromGrid.Reset().Set<FVector>("Location", At).Call(Manager))
		{
			for (auto& Tag : ReadTags(FromGrid.Params.data() + Offset))
			{
				All += " " + Tag;

				if (IsPlace(Tag))
				{
					How = "the game's grid";
					return Tag;
				}
			}
		}

		std::string Closest;
		double Distance = MostDistance;
		auto Volumes = GetVolumes();

		for (int i = 0; i < Volumes.Num(); ++i)
		{
			auto Volume = Volumes.at(i);
			int TagsOffset = Volume ? Volume->GetOffset("LocationTags", false) : -1;
			double Away = Volume ? FishBots::Dist2D(Volume->GetActorLocation(), At) : Distance;

			if (TagsOffset == -1 || Away >= Distance)
				continue;

			for (auto& Tag : ReadTags((uint8*)Volume + TagsOffset))
			{
				if (IsPlace(Tag))
				{
					Closest = Tag;
					Distance = Away;
				}
			}
		}

		How = std::format("{} named places, the grid says{}", Volumes.Num(), All.empty() ? " nothing" : All);
		Volumes.Free();
		return Closest;
	}

	inline void Show(AFortGameStateAthena* GameState)
	{
		int TagSize = GetTagSize(), Offset = GameState->GetOffset("GoldenPoiLocationTags", false);

		if (Offset == -1 || !TagSize || !FMemory::Realloc)
			return;

		auto& Tags = GameState->Get<TArray<uint8>>(Offset); // a tag container starts with its tags
		Tags.Data = (uint8*)FMemory::Realloc(Tags.Data, Places.size() * TagSize, 0);
		Tags.ArrayNum = Tags.ArrayMax = (int)Places.size();

		for (size_t i = 0; i < Places.size(); ++i)
		{
			auto Tag = UKismetStringLibrary::Conv_StringToName(std::wstring(Places[i].begin(), Places[i].end()).c_str());
			memcpy(Tags.Data + i * TagSize, &Tag, TagSize);
		}

		GameState->ForceNetUpdate();
	}

	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0;
		static bool bDumped = false;
		static std::vector<FVector> Seen;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (Time < Next || !GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		Next = Time + 1000;

		if (!bDumped && GameState->GetGamePhase() == EAthenaGamePhase::Warmup)
		{
			if (auto Class = FindObject<UClass>(L"/GoldenPOI/Gameplay/B_GoldenPOI_Manager_V2.B_GoldenPOI_Manager_V2_C"))
			{
				auto Managers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

				if (Managers.Num() > 0)
				{
					bDumped = true;
					BytecodeDump26::DumpClass(Managers.at(0), true);
					auto Volumes = GetVolumes();
					std::string Names;

					for (int i = 0; i < Volumes.Num() && i < 12; ++i)
					{
						int TagsOffset = Volumes.at(i)->GetOffset("LocationTags", false);

						for (auto& Tag : TagsOffset != -1 ? ReadTags((uint8*)Volumes.at(i) + TagsOffset) : std::vector<std::string>())
							Names += " " + Tag;
					}

					LOG_INFO(LogDev, "Hot spots: the game has {} managers for them (script written down), places' manager {}, {} named places:{}.", Managers.Num(),
						GetManager() ? GetManager()->GetName() : "missing", Volumes.Num(), Names);
					Volumes.Free();
				}

				Managers.Free();
			}
		}

		if (Places.size() >= MostPlaces)
			return;

		static UClass* SpawnerClass = nullptr;
		static ULONGLONG NextFind = 0;

		if (!SpawnerClass)
		{
			if (Time < NextFind)
				return;

			NextFind = Time + 5000;

			for (auto Path : { "/GoldenPOI/Gameplay/SuperDingo/B_Athena_SuperDingo_Spawner_GoldenPOI.B_Athena_SuperDingo_Spawner_GoldenPOI_C",
				"/GoldenPOI/Gameplay/B_Athena_SuperDingo_Spawner_GoldenPOI.B_Athena_SuperDingo_Spawner_GoldenPOI_C", "/GoldenPOI/Gameplay/SuperDingo/BGA_Athena_SuperDingo_GoldenPOI.BGA_Athena_SuperDingo_GoldenPOI_C" })
			{
				if (!SpawnerClass)
					SpawnerClass = FindObject<UClass>(std::string(Path));
			}

			if (!SpawnerClass)
				return;
		}

		auto Spawners = UGameplayStatics::GetAllActorsOfClass(GetWorld(), SpawnerClass);
		bool bNew = false;

		for (int i = 0; i < Spawners.Num() && Places.size() < MostPlaces; ++i)
		{
			auto At = Spawners.at(i)->GetActorLocation();

			if (std::any_of(Seen.begin(), Seen.end(), [&](const FVector& Place) { return FishBots::Dist2D(Place, At) < 100; }))
				continue;

			Seen.push_back(At);
			std::string How, Closest = FindPlace(At, How);
			LOG_INFO(LogDev, "Hot spots: drones at {:.0f} {:.0f}, {} ({}).", (double)At.X, (double)At.Y, Closest.empty() ? "near no named place" : Closest, How);

			static int Retries = 0;

			if (Closest.empty() && ++Retries <= 10)
				Seen.pop_back(); // the place may load later

			if (Closest.empty() || std::find(Places.begin(), Places.end(), Closest) != Places.end())
				continue;

			Places.push_back(Closest);
			bNew = true;
		}

		Spawners.Free();

		if (bNew)
			Show(GameState);
	}

	inline void Tick()
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-nohotspots") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Hot spots: caught a crash at exe+0x{:x}, so they're off this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
