#pragma once

// 26.x: animals. The living world manager should spawn them, but its TrySpawnEvent is an empty shell in this exe. So look up in
// the manager's own tables which animals this season has, and have the game's AI spawner make them near the players.
// The rest of the tables (bosses, guards, characters) is for characters26.h. (-noanimals turns the animals off.)

#include "reboot.h"
#include "ai26.h"
#include "bytecodedump26.h"
#include "DataTable.h"
#include "fishbots.h"
#include "livingworld26.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Animals26
{
	constexpr double VolumeDistance = 15000.0, ClosestToPlayer = 2500.0, RemoveDistance = 30000.0; // cm
	constexpr size_t MostAtOnce = 10;
	constexpr int MostPerMatch = 80;

	struct FKind
	{
		std::string Name;
		UClass* Class = nullptr; // the spawner data's blueprint
		int Requests = 0, Made = 0;
	};

	struct FAnimal
	{
		AActor* Actor;
		int Index, Serial;
	};

	// One thing the living world can do: which AI it makes, and in Object which places it wants (ProviderFiltersTagQuery).
	struct FEvent
	{
		std::string Name; // with the table it's from
		UObject* Object;
		int Index;
		std::vector<std::string> Spawners;
	};

	inline std::vector<FEvent> LivingEvents;
	inline std::vector<FKind> Kinds;
	inline bool bFailed = false;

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

	inline bool Has(const std::string& Text, std::initializer_list<const char*> Parts)
	{
		return std::any_of(Parts.begin(), Parts.end(), [&](const char* Part) { return Text.find(Part) != std::string::npos; });
	}

	inline bool IsSpawnerData(UStruct* Class)
	{
		static UStruct* Bases[] = { FishBots::NativeAI::FindScriptClass("FortAthenaAISpawnerData"), FishBots::NativeAI::FindScriptClass("FortAthenaAIBotSpawnerData") };

		for (; Class; Class = Class->GetSuperStruct())
		{
			if (Class == Bases[0] && Bases[0] || Class == Bases[1] && Bases[1])
				return true;
		}

		return false;
	}

	// Goes through the memory of a table row and finds every asset it names: soft references hold the package's and the asset's
	// name (4 bytes each in this exe), others are plain pointers.
	struct FReader
	{
		std::unordered_map<uint64, UObject*> Objects;
		std::unordered_map<uint32, std::string> Names;
		std::unordered_map<uint64, int> Visited; // address > how deep the look went there, for one asset or row
		int Left = 12000000; // values, so that this always ends

		const std::string& GetName(uint32 Value)
		{
			auto [Found, bNew] = Names.try_emplace(Value);

			if (bNew && (Value >> 16) < 2048)
			{
				FName Name{};
				Name.ComparisonIndex.Value = Value;
				BytecodeDump26::TryNameToString(&Name, &Found->second);
			}

			return Found->second;
		}

		void Scan(const void* From, size_t Size, int Depth, std::set<std::string>& Out)
		{
			Visited.clear();
			ScanDeeper(From, Size, Depth, Out);
		}

		void ScanDeeper(const void* From, size_t Size, int Depth, std::set<std::string>& Out)
		{
			std::vector<uint32> Values(Size / 4);

			if (Values.empty() || !Read(From, Values.data(), Values.size() * 4))
				return;

			for (size_t i = 0; i + 1 < Values.size() && Left > 0; ++i, --Left)
			{
				if (Values[i] && Values[i + 1])
				{
					auto Package = GetName(Values[i]);

					if (Package.size() > 5 && Package[0] == '/' && Package.find(' ') == std::string::npos)
					{
						if (auto Asset = GetName(Values[i + 1]); !Asset.empty() && Asset[0] != '/')
							Out.insert(Package + "." + Asset);

						continue;
					}
				}

				if (i % 2 || i + 3 >= Values.size())
					continue;

				uint64 Pointer = Values[i] | (uint64)Values[i + 1] << 32;

				if (Pointer < 0x10000 || Pointer > 0x7FFFFFFFFFFF)
					continue;

				if (auto Object = Objects.find(Pointer); Object != Objects.end())
				{
					auto Path = Object->second->GetPathName();

					if (Path.size() > 1 && Path[0] == '/' && !Path.starts_with("/Script/"))
						Out.insert(Path);

					continue;
				}

				int Count = (int)Values[i + 2], Max = (int)Values[i + 3];

				if (Depth <= 0 || Count <= 0 || Count > 64 || Max < Count || Max > 128)
					continue;

				if (auto [Before, bNew] = Visited.try_emplace(Pointer, Depth); bNew || Before->second < Depth)
				{
					Before->second = Depth;
					ScanDeeper((void*)Pointer, (std::min)(Count * 0x100, 0x1000), Depth - 1, Out);
				}
			}
		}
	};

	inline void ReadTables(UObject* Manager)
	{
		auto Started = GetTickCount64();
		static auto TableClass = FindObject<UClass>(L"/Script/Engine.DataTable");
		static auto ObjectClass = FindObject<UClass>(L"/Script/CoreUObject.Object");
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		static int RowStructOffset = FindOffsetStruct("/Script/Engine.DataTable", "RowStruct", false);

		if (!ChunkedObjects || !TableClass || !ObjectClass || !BlueprintClass || RowStructOffset == -1)
			return;

		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::filesystem::path(Temp) / L"FishMP";
		std::error_code Error;
		std::filesystem::create_directories(Folder, Error);
		std::ofstream Out(Folder / L"livingworld.txt");

		FReader Reader;
		std::set<std::string> Spawners; // paths of AI spawner data
		std::set<std::string> Seen;
		std::map<std::string, std::string> CameFrom; // asset > the table that names it
		std::deque<std::string> ToLoad;
		Reader.Objects.reserve(ChunkedObjects->Num());

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object || !Object->ClassPrivate)
				continue;

			Reader.Objects.emplace((uint64)Object, Object);

			if (Object->ClassPrivate == BlueprintClass && IsSpawnerData((UStruct*)Object))
			{
				Spawners.insert(Object->GetPathName());
				Out << "in memory: " << Object->GetPathName() << "\n";
			}
		}

		auto Add = [&](const std::string& From, const std::set<std::string>& Paths) {
			for (auto& Path : Paths)
			{
				Out << "    " << Path << "\n";
				auto Asset = Path.substr(Path.rfind('.') + 1);

				if (Asset.ends_with("_C") && Has(Asset, { "SpawnerData", "_AIBSD" }))
					Spawners.insert(Path);
				else if (!Asset.ends_with("_C") && Has(Asset, { "Table", "DT_", "Event", "Categor", "Lager", "LW", "LED_", "SpawnerData" }) && Seen.insert(Path).second)
				{
					ToLoad.push_back(Path);
					CameFrom[Path] = From.substr(From.rfind('.') + 1);
				}
			}
		};

		auto Config = *(UObject**)((uint8*)Manager + 0x318);

		if (!Config)
		{
			LOG_WARN(LogDev, "Animals: the living world has no config, so nothing says which animals there are.");
			return;
		}

		Out << "\nconfig " << Config->GetPathName() << "\n";
		std::set<std::string> Paths;
		Reader.Scan(Config, ((UStruct*)Config->ClassPrivate)->GetPropertiesSize(), 2, Paths);
		Add("config", Paths);
		int Tables = 0, Rows = 0, Events = 0;

		for (; !ToLoad.empty() && Tables < 80 && Reader.Left > 0; ToLoad.pop_front())
		{
			auto Path = ToLoad.front();
			auto Object = LoadObject<UObject>(Path, ObjectClass);

			// What a row points to: the event with its spawner data.
			if (Object && !Object->IsA(TableClass) && Has(Object->ClassPrivate->GetName(), { "LivingWorld", "Lager" }) && Events++ < 500)
			{
				Out << "\nevent " << Path << " of " << Object->ClassPrivate->GetName() << "\n";
				std::set<std::string> EventPaths;
				Reader.Scan(Object, ((UStruct*)Object->ClassPrivate)->GetPropertiesSize(), 3, EventPaths);
				Add(Path, EventPaths);
				FEvent Event{ CameFrom[Path] + "/" + Object->GetName(), Object, Object->InternalIndex };

				for (auto& Found : EventPaths)
				{
					if (Found.ends_with("_C") && Has(Found, { "SpawnerData", "_AIBSD" }))
						Event.Spawners.push_back(Found);
				}

				if (!Event.Spawners.empty())
				{
					Object->AddToRoot();
					LivingEvents.push_back(Event);
				}

				continue;
			}

			if (!Object || !Object->IsA(TableClass))
			{
				Out << "\n" << (Object ? "not a table: " : "can't load: ") << Path << "\n";
				continue;
			}

			auto Table = (UDataTable*)Object;
			auto RowStruct = Object->Get<UStruct*>(RowStructOffset);

			if (!RowStruct)
				continue;

			++Tables;
			Out << "\ntable " << Path << " of " << ((UObject*)RowStruct)->GetName() << "\n";

			for (auto& Pair : Table->GetRowMap())
			{
				if (!Pair.Second || Rows++ > 1500)
					continue;

				Out << "  row " << Reader.GetName(Pair.First.ComparisonIndex.Value) << "\n";
				std::set<std::string> RowPaths;
				Reader.Scan(Pair.Second, RowStruct->GetPropertiesSize(), 2, RowPaths);
				Add(Path, RowPaths);
			}
		}

		std::string Animals, Others;

		if (Reader.Left <= 0)
			LOG_WARN(LogDev, "Animals: stopped reading early, so some may be missing.");

		for (auto& Path : Spawners)
		{
			auto Name = Path.substr(Path.rfind('.') + 1);
			bool bAnimal = Has(Name, { "Irwin", "Labrador", "Boar", "Wolf", "Chicken", "Raptor", "Frog", "Crow", "Wildlife", "Prey" }) && !Has(Name, { "Boss", "Henchm", "Guard", "Base_C" });

			if (!bAnimal)
			{
				if (Others.size() < 1500)
					Others += " " + Name;

				continue;
			}

			auto Class = LoadObject<UClass>(Path, BlueprintClass);
			Animals += " " + Name + (Class ? "" : " (can't load)");

			if (Class && IsSpawnerData(Class))
			{
				Class->AddToRoot();
				Kinds.push_back({ Name, Class });
			}
		}

		LOG_INFO(LogDev, "Animals: read {} tables with {} rows and {} events in {} ms. Animals:{}.", Tables, Rows, (std::min)(Events, 500), GetTickCount64() - Started, Animals.empty() ? " none" : Animals);
		LOG_INFO(LogDev, "Animals: other AI in there:{}.", Others.empty() ? " none" : Others);
	}

	// The ground below a place, if it's the open landscape (not a roof, a tree or the sea).
	inline bool FindGround(AActor* Anyone, FVector& At)
	{
		static FishBots::FnCall Call("/Script/Engine.KismetSystemLibrary.LineTraceSingleByProfile");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		static int ComponentOffset = FindOffsetStruct("/Script/Engine.HitResult", "Component", false);
		static int NormalOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactNormal", false);
		static int PointOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactPoint", false);
		static FName Profile = UKismetStringLibrary::Conv_StringToName(L"Pawn");
		int HitOffset = Call.Offset("OutHit");

		if (!Call.IsValid() || !Library || HitOffset == -1 || ComponentOffset <= 0 || NormalOffset <= 0 || PointOffset <= 0)
			return false;

		Call.Reset().Set<UObject*>("WorldContextObject", Anyone).Set("Start", At + FVector{ 0, 0, 6000 }).Set("End", At - FVector{ 0, 0, 8000 })
			.Set("ProfileName", Profile).Set("bIgnoreSelf", true).Call(Library);

		if (!Call.Get<bool>("ReturnValue", false))
			return false;

		auto Hit = Call.Params.data() + HitOffset;
		auto Component = ((TWeakObjectPtr<UObject>*)(Hit + ComponentOffset))->Get();

		if (!Component || ((FVector*)(Hit + NormalOffset))->Z < 0.8 || Component->GetFullName().find("andscape") == std::string::npos)
			return false;

		At = *(FVector*)(Hit + PointOffset);
		return true;
	}

	// A place in one of the living world's areas near a player, or else just somewhere around them.
	inline bool FindPlace(const std::vector<FVector>& Players, AActor* Anyone, FVector& Result)
	{
		static auto VolumeClass = FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldVolume");
		static FishBots::FnCall Bounds("/Script/Engine.Actor.GetActorBounds");
		auto& Player = Players[rand() % Players.size()];
		std::vector<std::pair<FVector, FVector>> Areas;

		if (VolumeClass && Bounds.IsValid())
		{
			auto Volumes = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VolumeClass);

			for (int i = 0; i < Volumes.Num(); ++i)
			{
				if (!Volumes.at(i))
					continue;

				Bounds.Reset().Call(Volumes.at(i));
				auto Middle = Bounds.Get<FVector>("Origin");

				if (Vehicles26::Distance(Middle, Player) < VolumeDistance)
					Areas.push_back({ Middle, Bounds.Get<FVector>("BoxExtent") });
			}

			Volumes.Free();
		}

		for (int Try = 0; Try < 6; ++Try)
		{
			FVector At = Player;

			if (!Areas.empty() && Try < 4)
			{
				auto& [Middle, Extent] = Areas[rand() % Areas.size()];
				At = Middle;
				At.X += FishBots::RandomRange(-1.f, 1.f) * (std::min)((double)Extent.X, 5000.0);
				At.Y += FishBots::RandomRange(-1.f, 1.f) * (std::min)((double)Extent.Y, 5000.0);
			}
			else
			{
				float Angle = FishBots::RandomRange(0.f, 6.283f), Far = FishBots::RandomRange(4000.f, 9000.f);
				At.X += std::cos(Angle) * Far;
				At.Y += std::sin(Angle) * Far;
			}

			if (!FindGround(Anyone, At) || std::any_of(Players.begin(), Players.end(), [&](const FVector& Other) { return Vehicles26::Distance(Other, At) < ClosestToPlayer; }))
				continue;

			At.Z += 120;
			Result = At;
			return true;
		}

		return false;
	}

	inline bool Request(FKind& Kind, const FVector& At)
	{
		auto Base = FishBots::NativeAI::FindScriptClass("FortAthenaAISpawnerData");
		static FishBots::FnCall Create(FishBots::NativeAI::FindAIFnPath("FortAthenaAISpawnerData.CreateComponentListFromClass"));
		static FishBots::FnCall Spawn(FishBots::NativeAI::FindAIFnPath("AthenaAISpawner.RequestSpawn"));
		auto Spawner = FishBots::NativeAI::GetAISpawner();

		if (!Base || !Spawner || !Create.IsValid() || !Spawn.IsValid())
			return false;

		Create.Reset().Set<UObject*>("AISpawnerDataClass", Kind.Class).Set<UObject*>("OuterObject", GetWorld()).Call(Base->CreateDefaultObject());
		auto List = Create.Get<UObject*>("ReturnValue", nullptr);

		if (!List)
			return false;

		FTransform Transform{};
		Transform.Translation = At;
		Transform.Scale3D = FVector(1, 1, 1);
		FRotator Facing{};
		Facing.Yaw = FishBots::RandomRange(-180.f, 180.f);
		Transform.Rotation = Facing.Quaternion();
		Spawn.Reset().Set<UObject*>("AISpawnerComponentList", List).Set<FTransform>("SpawnTransform", Transform).Set<bool>("bUrgentRequest", true).Call(Spawner);
		return Spawn.Get<int>("ReturnValue", -1) >= 0;
	}

	inline void TickUnguarded()
	{
		static bool bRead = false;
		static ULONGLONG PlayersSince = 0, RequestedAt = 0;
		static std::vector<FAnimal> Animals;
		static int Total = 0, Wanted = -1;
		static FVector WantedAt{};
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		auto Players = Vehicles26::GetPlayerLocations();

		if (Players.empty())
			return;

		if (!PlayersSince)
			PlayersSince = Time;

		if (!bRead)
		{
			if (Time - PlayersSince < 5000) // reading takes a moment, so in the lobby and not while somebody joins
				return;

			bRead = true;

			if (auto Manager = LivingWorld26::FindManager(GameState))
				ReadTables(Manager);
		}

		// Bots are recognised by their controllers when they show up, so not before all of them are there.
		if (Kinds.empty() || GameState->GetGamePhase() < EAthenaGamePhase::SafeZones || FishBots::NativeAI::HasPending())
			return;

		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (Wanted != -1)
		{
			auto Pawns = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PawnClass);
			AActor* Found = nullptr;

			for (int i = 0; i < Pawns.Num() && !Found; ++i)
			{
				auto Pawn = Pawns.at(i);

				if (Pawn && Vehicles26::Distance(Pawn->GetActorLocation(), WantedAt) < 1500 && ((UObject*)Pawn->ClassPrivate)->GetName().find("PlayerPawn") == std::string::npos
					&& std::none_of(Animals.begin(), Animals.end(), [&](const FAnimal& Animal) { return Animal.Actor == Pawn; }))
					Found = Pawn;
			}

			Pawns.Free();
			auto& Kind = Kinds[Wanted];

			if (Found)
			{
				Animals.push_back({ Found, Found->InternalIndex, Vehicles26::GetSerial(Found) });
				AI26::RegisterInvoker(Found);
				Wanted = -1;

				if (Kind.Made++ < 3)
					LOG_INFO(LogDev, "Animals: {} is {} at {:.0f} {:.0f} {:.0f}.", Kind.Name, Found->GetName(), (double)WantedAt.X, (double)WantedAt.Y, (double)WantedAt.Z);
			}
			else if (Time - RequestedAt > 10000)
			{
				Wanted = -1;
				LOG_WARN(LogDev, "Animals: asked for {}, but nothing came.", Kind.Name);
			}

			return;
		}

		std::erase_if(Animals, [&](const FAnimal& Animal) {
			auto Item = GetItemByIndex(Animal.Index);

			if (!Item || Item->Object != Animal.Actor || Item->SerialNumber != Animal.Serial || Animal.Actor->IsActorBeingDestroyed())
				return true;

			auto At = Animal.Actor->GetActorLocation();

			if (std::any_of(Players.begin(), Players.end(), [&](const FVector& Player) { return Vehicles26::Distance(Player, At) < RemoveDistance; }))
				return false;

			Animal.Actor->K2_DestroyActor();
			return true;
		});

		if (Animals.size() >= MostAtOnce || Total >= MostPerMatch || Time - RequestedAt < 4000)
			return;

		std::vector<int> Working;

		for (int i = 0; i < (int)Kinds.size(); ++i)
		{
			if (Kinds[i].Made > 0 || Kinds[i].Requests < 2) // two tries for each
				Working.push_back(i);
		}

		if (Working.empty())
		{
			LOG_WARN(LogDev, "Animals: none of the {} kinds can be spawned, giving up.", Kinds.size());
			Kinds.clear();
			return;
		}

		RequestedAt = Time;
		FVector At{};
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());
		auto Anyone = Controllers.Num() > 0 ? Controllers.at(0) : nullptr;
		Controllers.Free();

		if (!Anyone || !FindPlace(Players, Anyone, At))
			return;

		int Chosen = Working[rand() % Working.size()];
		++Kinds[Chosen].Requests;

		if (!Request(Kinds[Chosen], At))
		{
			LOG_WARN(LogDev, "Animals: the AI spawner refused {}.", Kinds[Chosen].Name);
			return;
		}

		++Total;
		Wanted = Chosen;
		WantedAt = At;
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noanimals") != std::string::npos;
		static ULONGLONG Next = 0;

		if (bOff || bFailed || !RvaOnBuild(26.30, 1) || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "Animals: caught a crash at exe+0x{:x}, so there are none this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
