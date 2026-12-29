#pragma once

// Where bots land on 26.x: spread over the whole island, at the named places first.
//
// The server only has the map loaded around players and bots, so in the lobby nobody knows where the chests are. While
// players wait, "scouts" (empty actors that make the server load the map around them) hop over the island and write down
// every chest and named place. Off with -nobotscout on the server's command line.

#include "fishbots.h"
#include "fishbots_stuck.h"
#include "GameplayTagContainer.h"
#include <algorithm>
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

		constexpr int FollowersPerPlayer = 3;
		inline int Waiting = 0;              // Bots that stay on the bus until a player jumps.
		inline std::vector<int> Followed;    // Pawns that already got their bots.

		// The middle of a place. Its volume says it's at 0 0 (its shape has the position), so ask for its bounds. False when
		// those don't say either: 35 of 49 bots once dropped on the middle of the map.
		inline bool GetCenter(AActor* Volume, FVector& Out)
		{
			static FnCall Bounds("/Script/Engine.Actor.GetActorBounds");

			if (!Bounds.IsValid())
				return false;

			Bounds.Reset().Set("bOnlyCollidingComponents", false).Set("bIncludeFromChildActors", false).Call(Volume);
			Out = Bounds.Get<FVector>("Origin", FVector());
			auto Extent = Bounds.Get<FVector>("BoxExtent", FVector());

			return (std::abs((double)Out.X) > 100 || std::abs((double)Out.Y) > 100) && Extent.X > 100 && Extent.X < 60000;
		}

		inline void Collect(bool bLobby)
		{
			// Only those near the lobby belong to it. In a test match much of the island is still loaded when the scouts start: they
			// took 581 of its chests for the lobby's, found 43 others, and no bot had a place to land (26.30, 29 December).
			std::vector<FVector> Lobby;

			if (bLobby)
			{
				static auto StartClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStartWarmup");
				auto Starts = StartClass ? UGameplayStatics::GetAllActorsOfClass(GetWorld(), StartClass) : TArray<AActor*>();

				for (int i = 0; i < Starts.Num(); ++i)
				{
					if (Starts.at(i))
						Lobby.push_back(Starts.at(i)->GetActorLocation());
				}

				Starts.Free();
			}

			int Kept = 0, Far = 0;
			auto Containers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());

			for (int i = 0; i < Containers.Num(); ++i)
			{
				auto Container = Containers.at(i);

				if (!Container || Container->GetName().find("Chest") == std::string::npos)
					continue;

				auto Where = Container->GetActorLocation();

				if (bLobby && !Lobby.empty() && std::none_of(Lobby.begin(), Lobby.end(), [&](const FVector& Start) { return Dist2D(Start, Where) < 30000; }))
				{
					++Far;
					continue;
				}

				Kept += bLobby;

				if (Seen.insert({ (int)(Where.X / 50), (int)(Where.Y / 50) }).second && !bLobby)
					Chests.push_back(Where);
			}

			Containers.Free();

			if (bLobby)
				LOG_INFO(LogBots, "FishBots: {} chests belong to the lobby, {} loaded ones to the island.", Kept, Far);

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

					FVector Center;

					if (std::none_of(Named.begin(), Named.end(), [&](const FPlace& Place) { return Place.Name == Name; }) && GetCenter(Volume, Center))
						Named.push_back({ Name, Center });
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

		// Called every tick. Scouts from the first player's arrival in the lobby until the bus starts (a test match has no player).
		inline void Tick(EAthenaGamePhase Phase, float Time)
		{
			static bool bOff = std::string(GetCommandLineA()).find("-nobotscout") != std::string::npos;

			if (!HasServerFixes() || bOff || bDone)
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

			if (Phase != EAthenaGamePhase::Warmup || (HumansInMatch() == 0 && !TestMode::IsOn()))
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
				NextStep = Time + (TestMode::IsOn() ? 2.f : 1.f) * ScoutTime; // Without a player the map loads slower.
				return;
			}

			if (Time < NextStep && NextStep < Time + 10.f)
				return;

			Collect(false);
			RemoveScouts();
			SendScouts();
			NextStep = Time + (TestMode::IsOn() ? 2.f : 1.f) * ScoutTime; // Without a player the map loads slower.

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
					if (Other != B && Other->IsAlive() && Other->JumpTime != 0.f && Dist2D(Other->DropLocation, Spot) < 2500)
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

		// When the bus is closest to the bot's place, a little early because it glides on. A few bots wait for the players,
		// so there's somebody near wherever they land.
		inline float PickJumpTime(Bot* B)
		{
			float First = BusPath.DropStart + 0.5f, Last = BusPath.DropEnd - 1.f;

			if (Waiting < (std::min)(HumansInMatch() * FollowersPerPlayer, (int)AllBots.size() / 3))
			{
				Waiting++;
				return Last - RandomRange(0.f, 5.f);
			}

			double Along = (B->DropLocation.X - BusPath.Start.X) * BusPath.DirX + (B->DropLocation.Y - BusPath.Start.Y) * BusPath.DirY;
			float Best = BusPath.StartTime + (float)(Along / BusPath.Speed) - RandomRange(1.f, 7.f);

			if (Best < First)
				return First + RandomRange(0.f, 6.f);

			return Best > Last ? Last - RandomRange(0.f, 6.f) : Best;
		}

		// A chest 40 to 120 m from the player: near, but not on top of them.
		inline bool PickNear(Bot* B, const FVector& Player)
		{
			std::vector<FVector> Near;

			for (auto& Chest : Chests)
			{
				double Distance = Dist2D(Chest, Player);

				if (Distance > 4000 && Distance < 12000)
					Near.push_back(Chest);
			}

			if (Near.empty())
				return false;

			B->DropLocation = Near.at(std::rand() % Near.size());
			return true;
		}

		inline AActor* GetFollowed(Bot* B)
		{
			auto& AlivePlayers = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PC = AlivePlayers.at(i);

				if (auto Pawn = PC ? PC->GetPawn() : nullptr; Pawn && Pawn->InternalIndex == B->FollowIndex)
					return Pawn;
			}

			return nullptr;
		}

		// While it's still high up, keep the drop spot near where the player is heading.
		inline void Follow(Bot* B, float Time)
		{
			if (B->FollowIndex == -1 || Time < B->NextFollowTime)
				return;

			B->NextFollowTime = Time + 2.f;

			if (auto Player = GetFollowed(B))
			{
				double Distance = Dist2D(B->DropLocation, Player->GetActorLocation());

				if (Distance < 4000 || Distance > 12000)
					PickNear(B, Player->GetActorLocation());
			}
		}

		// Called every tick: when a player jumps, the bots that waited for one jump right after.
		inline void SendFollowers(float Time)
		{
			if (!HasServerFixes() || !BusPath.bValid || Time < BusPath.DropStart || Time > BusPath.DropEnd + 1.f || Chests.empty())
				return;

			auto& AlivePlayers = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PC = AlivePlayers.at(i);
				auto Pawn = PC ? PC->GetPawn() : nullptr;

				if (!Pawn || std::find(Followed.begin(), Followed.end(), Pawn->InternalIndex) != Followed.end())
					continue;

				Followed.push_back(Pawn->InternalIndex);
				int Sent = 0;

				// AllBots boarded in this order, so the ones that wait come first.
				for (auto B : AllBots)
				{
					if (Sent >= FollowersPerPlayer)
						break;

					if (!B->IsAlive() || B->State != EBotState::InBus || !B->bDropPicked || B->FollowIndex != -1)
						continue;

					B->FollowIndex = Pawn->InternalIndex;
					B->JumpTime = Time + RandomRange(0.5f, 4.f);
					PickNear(B, Pawn->GetActorLocation());
					Sent++;
				}

				LOG_INFO(LogBots, "FishBots: a player jumped at {:.0f} {:.0f}, {} bots follow.", (double)Pawn->GetActorLocation().X, (double)Pawn->GetActorLocation().Y, Sent);
			}
		}

		// Where every living bot is, twice a minute, and how far the players are from the nearest one.
		inline void LogPositions(float Time)
		{
			static float NextLog = 0.f;

			if (NextLog > Time + 31.f)
				NextLog = 0.f; // The clock restarted with a new match.

			if (!HasServerFixes() || Time < NextLog)
				return;

			NextLog = Time + 30.f;
			std::string Line;
			std::vector<FVector> Spots;

			for (auto B : AllBots)
			{
				if (!B->IsAlive() || B->State == EBotState::InBus || B->State == EBotState::Warmup || !HasLivePawn(B))
					continue;

				auto Spot = B->Pawn->GetActorLocation();
				Spots.push_back(Spot);
				Line += std::format(" {} ({:.0f} {:.0f})", Stuck::BotName(B), (double)Spot.X, (double)Spot.Y);
			}

			if (Spots.empty())
				return;

			auto& AlivePlayers = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PC = AlivePlayers.at(i);
				auto Pawn = PC ? PC->GetPawn() : nullptr;

				if (!Pawn)
					continue;

				auto Player = Pawn->GetActorLocation();
				double Nearest = 1e18;

				for (auto& Spot : Spots)
					Nearest = (std::min)(Nearest, Dist2D(Spot, Player));

				LOG_INFO(LogBots, "FishBots: a player is at {:.0f} {:.0f}, the nearest bot is {:.0f} m away.", (double)Player.X, (double)Player.Y, Nearest / 100);
			}

			LOG_INFO(LogBots, "FishBots: {} bots on the island:{}", Spots.size(), Line);
		}

		// Something crashed: bots land around the players instead.
		inline void GiveUp()
		{
			bDone = true;
			Places.clear();
		}

		inline bool IsDone() { return bDone; }

		inline void Reset()
		{
			RemoveScouts();
			Places.clear();
			Named.clear();
			Chests.clear();
			Seen.clear();
			Points.clear();
			Followed.clear();
			Waiting = 0;
			bStarted = bDone = false;
		}
	}
}
