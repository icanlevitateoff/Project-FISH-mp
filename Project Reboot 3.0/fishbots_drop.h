#pragma once

// Where bots land on 26.x: spread over the whole island, at the named places first.
//
// The server only has the map loaded around players and bots, so in the lobby nobody knows where the chests are. While
// players wait, "scouts" (empty actors that make the server load the map around them) hop over the island and write down
// every chest and named place. Off with -nobotscout on the server's command line.

#include "fishbots.h"
#include "fishbots_stuck.h"
#include "GameplayTagContainer.h"
#include <map>
#include <set>

namespace FishBots
{
	namespace Drop
	{
		constexpr double IslandRadius = 120000.0, ScoutStep = 24000.0;
		constexpr int ScoutsAtOnce = 8;
		constexpr float ScoutTime = 3.f; // Seconds a group stays, so the map around it can load.

		struct FPlace
		{
			std::string Name;
			FVector Center;
			int Chests = 0;
			int Bots = 0; // How many were sent here.
		};

		struct FScout { AActor* Actor; int Index; };

		inline std::vector<FPlace> Places;
		inline std::vector<FPlace> Named;   // Named places seen by the scouts.
		inline std::vector<FVector> Chests;
		inline std::set<std::pair<int, int>> Seen; // Chests already written down, and those on the lobby island.
		inline std::vector<FVector> Points; // Still to visit.
		inline std::vector<FScout> Scouts;
		inline float NextStep = -1.f;
		inline bool bStarted = false, bDone = false;

		inline void Collect(bool bLobby)
		{
			auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());

			for (int i = 0; i < Containers.Num(); ++i)
			{
				auto Container = Containers.at(i);

				if (!Container || Container->GetName().find("Chest") == std::string::npos)
					continue;

				auto Where = Container->GetActorLocation();

				if (Seen.insert({ (int)(Where.X / 50), (int)(Where.Y / 50) }).second && !bLobby)
					Chests.push_back(Where);
			}

			Containers.Free();

			static auto VolumeClass = FindObject<UClass>("/Script/FortniteGame.FortPoiVolume");
			static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
			int TagSize = TagStruct ? TagStruct->GetPropertiesSize() : 0;

			if (bLobby || !VolumeClass || TagSize < 4 || TagSize > (int)sizeof(FName))
				return;

			auto Volumes = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VolumeClass);

			for (int i = 0; i < Volumes.Num(); ++i)
			{
				auto Volume = Volumes.at(i);
				int TagsOffset = Volume ? Volume->GetOffset("LocationTags", false) : -1;

				if (TagsOffset == -1)
					continue;

				auto& Tags = Volume->Get<TArray<uint8>>(TagsOffset); // A tag container starts with its tag array.

				for (int t = 0; t < Tags.Num() && t < 16; ++t)
				{
					FName Tag; // 4 or 8 bytes in the game, depending on the build.
					memcpy(&Tag, (uint8*)Tags.Data + (size_t)t * TagSize, TagSize);
					auto Name = Tag.ToString();

					if (Name.find(".POI.") == std::string::npos)
						continue;

					if (std::none_of(Named.begin(), Named.end(), [&](const FPlace& Place) { return Place.Name == Name; }))
						Named.push_back({ Name, Volume->GetActorLocation() });
				}
			}

			Volumes.Free();
		}

		inline void RemoveScouts()
		{
			for (auto& Scout : Scouts)
			{
				if (IsLive(Scout.Actor, Scout.Index))
					Scout.Actor->K2_DestroyActor();
			}

			Scouts.clear();
		}

		inline void SendScouts()
		{
			static auto ScoutClass = FindObject<UClass>("/Script/Engine.CameraActor");

			while (ScoutClass && !Points.empty() && Scouts.size() < ScoutsAtOnce)
			{
				auto Scout = GetWorld()->SpawnActor<AActor>(ScoutClass, Points.back(), FRotator{ 0, 0, 0 }.Quaternion(), FVector(1, 1, 1),
					CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
				Points.pop_back();

				if (!Scout)
					continue;

				Scouts.push_back({ Scout, Scout->InternalIndex });
				Stuck::AddStreamingSource(Scout);
			}
		}

		// Where most chests are close together, for when the map doesn't tell its named places.
		inline void FindCrowdedPlaces()
		{
			std::map<std::pair<int, int>, FPlace> Cells;

			for (auto& Chest : Chests)
			{
				auto& Cell = Cells[{ (int)std::floor(Chest.X / 8000.0), (int)std::floor(Chest.Y / 8000.0) }];
				Cell.Center.X += Chest.X;
				Cell.Center.Y += Chest.Y;
				Cell.Chests++;
			}

			std::vector<FPlace> Sorted;

			for (auto& [Key, Cell] : Cells)
			{
				Cell.Center.X /= Cell.Chests;
				Cell.Center.Y /= Cell.Chests;
				Sorted.push_back(Cell);
			}

			std::sort(Sorted.begin(), Sorted.end(), [](const FPlace& A, const FPlace& B) { return A.Chests > B.Chests; });

			for (auto& Cell : Sorted)
			{
				if (Places.size() >= 20 || Cell.Chests < 4)
					break;

				if (std::none_of(Places.begin(), Places.end(), [&](const FPlace& Place) { return Dist2D(Place.Center, Cell.Center) < 14000; }))
				{
					Cell.Name = "place " + std::to_string(Places.size() + 1);
					Places.push_back(Cell);
				}
			}
		}

		inline void Finish()
		{
			RemoveScouts();
			bDone = true;
			Places.clear();

			for (auto Place : Named)
			{
				for (auto& Chest : Chests)
				{
					if (Dist2D(Chest, Place.Center) < 9000)
						Place.Chests++;
				}

				if (Place.Chests >= 3)
					Places.push_back(Place);
			}

			bool bNamed = Places.size() >= 5;

			if (!bNamed)
			{
				Places.clear();
				FindCrowdedPlaces();
			}

			LOG_INFO(LogBots, "FishBots: scouts found {} chests and {} named places, bots spread over {} places ({}).", Chests.size(), Named.size(), Places.size(),
				bNamed ? "the named ones" : "where most chests are");

			for (auto& Place : Places)
				LOG_INFO(LogBots, "FishBots: {} at {:.0f} {:.0f}, {} chests.", Place.Name, (double)Place.Center.X, (double)Place.Center.Y, Place.Chests);
		}

		// Called every tick. Scouts from the first player's arrival in the lobby until the bus starts.
		inline void Tick(EAthenaGamePhase Phase, float Time)
		{
			static bool bOff = std::string(GetCommandLineA()).find("-nobotscout") != std::string::npos;

			if (Fortnite_Version < 26 || bOff || bDone)
				return;

			if (Phase > EAthenaGamePhase::Warmup)
			{
				if (bStarted)
				{
					Collect(false);
					Finish(); // The bus came early: use what there is.
				}

				bDone = true;
				return;
			}

			if (Phase != EAthenaGamePhase::Warmup || HumansInMatch() == 0)
				return;

			if (!bStarted)
			{
				bStarted = true;
				Collect(true);

				for (double X = -IslandRadius; X <= IslandRadius; X += ScoutStep)
				{
					for (double Y = -IslandRadius; Y <= IslandRadius; Y += ScoutStep)
					{
						if (X * X + Y * Y <= IslandRadius * IslandRadius)
							Points.push_back(FVector(X, Y, 3000));
					}
				}

				static std::mt19937 Rng{ std::random_device{}() };
				std::shuffle(Points.begin(), Points.end(), Rng); // So an early bus still leaves places all over.
				LOG_INFO(LogBots, "FishBots: scouting {} points of the island for places to land.", Points.size());
				SendScouts();
				NextStep = Time + ScoutTime;
				return;
			}

			if (Time < NextStep && NextStep < Time + 10.f)
				return;

			Collect(false);
			RemoveScouts();
			SendScouts();
			NextStep = Time + ScoutTime;

			if (Scouts.empty())
				Finish();
		}

		// Sends the bot to a chest at the place with the fewest bots. False when the scouts found too little.
		inline bool Pick(Bot* B, const std::vector<FVector>& HumanSpots)
		{
			if (Places.size() < 5)
				return false;

			FPlace* Place = nullptr;

			// One in five lands somewhere else, like players who avoid the named places.
			if (RandomRange(0.f, 1.f) > 0.2f)
			{
				int Ties = 0;

				for (auto& Other : Places)
				{
					if (!Place || Other.Bots < Place->Bots)
					{
						Place = &Other;
						Ties = 1;
					}
					else if (Other.Bots == Place->Bots && std::rand() % ++Ties == 0)
					{
						Place = &Other;
					}
				}
			}

			std::vector<FVector> Spots;

			for (auto& Chest : Chests)
			{
				if (Place && Dist2D(Chest, Place->Center) > 9000)
					continue;

				if (std::none_of(HumanSpots.begin(), HumanSpots.end(), [&](const FVector& Human) { return Dist2D(Human, Chest) < 5000; }))
					Spots.push_back(Chest);
			}

			if (Place)
				Place->Bots++; // Also when it's full of players, so the next bot tries another one.

			if (Spots.empty())
				Spots = Chests;

			int BestCrowd = INT_MAX;

			for (int Try = 0; Try < 6; ++Try)
			{
				auto& Spot = Spots.at(std::rand() % Spots.size());
				int Crowd = 0;

				for (auto Other : AllBots)
				{
					if (Other != B && Other->IsAlive() && Other->State != EBotState::InBus && Dist2D(Other->DropLocation, Spot) < 2500)
						++Crowd;
				}

				if (Crowd < BestCrowd)
				{
					BestCrowd = Crowd;
					B->DropLocation = Spot;
				}
			}

			static int Logged = 0;

			if (Logged++ < 100)
				LOG_INFO(LogBots, "FishBots: {} drops at {} ({:.0f} {:.0f}).", Stuck::BotName(B), Place ? Place->Name : "a random chest",
					(double)B->DropLocation.X, (double)B->DropLocation.Y);

			return true;
		}

		// Something crashed: bots land around the players instead.
		inline void GiveUp()
		{
			bDone = true;
			Places.clear();
		}

		inline void Reset()
		{
			RemoveScouts();
			Places.clear();
			Named.clear();
			Chests.clear();
			Seen.clear();
			Points.clear();
			bStarted = bDone = false;
		}
	}
}
