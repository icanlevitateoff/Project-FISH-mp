#pragma once

// 28.00: the bosses of the Underground Society, their guards and their vaults. The living world would make them, but that never starts
// in this exe. characters26.h makes them instead, and this says who belongs where:
//  - Who there is: every spawner in the folders of the bosses and guards, from the game's own list of files.
//  - Where: at the living world's places whose tags name them. A stronghold (a vault with a lock) that has no boss after a while gets
//    one that fits its name, or else one that isn't used yet.
// Whoever dies leaves what they carried; a boss also leaves the card of its stronghold. The lock's own blueprint opens the vault, and
// if its door stays solid on the server, everybody may walk through it.
// Log lines start with "Bosses:". (-nocharacters turns all of it off.)

#include "reboot.h"
#include "animals26.h"
#include "fishbots.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "GameplayStatics.h"
#include "KismetStringLibrary.h"
#include "selftest.h"
#include "vehicles26.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace Bosses28
{
	constexpr double StrongholdSize = 15000.0, DoorReach = 2500.0; // cm

	struct FSpawner
	{
		std::string Path; // of its class
		std::string Name;
		std::vector<std::string> Words;
		bool bBoss = false;
	};

	struct FStronghold
	{
		std::string Name; // Yacht, Train, ...
		FVector At{}; // of its lock
		ULONGLONG SeenAt = 0; // when a player first came near
		bool bAsked = false;
	};

	struct FBoss
	{
		int Index, Serial;
		std::string Stronghold;
	};

	struct FOpened
	{
		AFortPlayerControllerAthena* Controller; // only compared
		FVector Lock{};
		ULONGLONG At = 0;
	};

	inline std::vector<FSpawner> Spawners;
	inline std::vector<FStronghold> Strongholds;
	inline std::vector<FBoss> Bosses;
	inline std::vector<FOpened> Opened;

	inline std::string Lower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		return Text;
	}

	// The words of a name that say something: BP_AIBSD_PaprikaBoss_GrandGlacier has boss, grand and glacier.
	inline std::vector<std::string> GetWords(const std::string& Name)
	{
		static const char* Empty[] = { "bp", "aibsd", "ai", "bot", "npc", "athena", "spawner", "spawn", "data", "location", "loc", "paprika", "the", "bsd", "default" };
		std::vector<std::string> Words;
		std::string Word;

		auto Finish = [&]() {
			auto Text = Lower(Word);
			Word.clear();

			if (Text.size() >= 2 && std::none_of(std::begin(Empty), std::end(Empty), [&](const char* Known) { return Text == Known; }) && std::find(Words.begin(), Words.end(), Text) == Words.end())
				Words.push_back(Text);
		};

		for (size_t i = 0; i < Name.size(); ++i)
		{
			auto c = (unsigned char)Name[i];

			if (!std::isalpha(c))
			{
				Finish();
				continue;
			}

			if (std::isupper(c) && !Word.empty() && std::islower((unsigned char)Word.back()))
				Finish();

			Word += (char)c;
		}

		Finish();
		return Words;
	}

	inline bool HasWord(const std::vector<std::string>& Words, std::initializer_list<const char*> Parts)
	{
		return std::any_of(Words.begin(), Words.end(), [&](const std::string& Word) { return Animals26::Has(Word, Parts); });
	}

	// How many words two names share, not counting what every boss or guard has.
	inline int Compare(const std::vector<std::string>& A, const std::vector<std::string>& B)
	{
		int Score = 0;

		for (auto& One : A)
		{
			if (HasWord({ One }, { "boss", "guard", "hench", "stronghold", "society" }))
				continue;

			for (auto& Other : B)
			{
				if (One == Other || One.size() >= 4 && Other.size() >= 4 && (One.find(Other) != std::string::npos || Other.find(One) != std::string::npos))
				{
					++Score;
					break;
				}
			}
		}

		return Score;
	}

	// Everything in a folder of the game's files, without loading any of it: package and name.
	inline std::vector<std::pair<std::string, std::string>> ListFiles(const std::string& Root)
	{
		std::vector<std::pair<std::string, std::string>> Files;
		static auto Helpers = FindObject<UObject>("/Script/AssetRegistry.Default__AssetRegistryHelpers");
		static int PackageOffset = FindOffsetStruct("/Script/CoreUObject.AssetData", "PackageName", false), NameOffset = FindOffsetStruct("/Script/CoreUObject.AssetData", "AssetName", false);
		static auto DataStruct = FindObject<UStruct>("/Script/CoreUObject.AssetData");
		SelfTest::Params Get("/Script/AssetRegistry.AssetRegistryHelpers.GetAssetRegistry"), List("/Script/AssetRegistry.AssetRegistry.GetAssetsByPath");
		auto Registry = Helpers && Get.Call(Helpers) ? Get.Get<UObject*>("ReturnValue", nullptr) : nullptr;

		if (!Registry || !List.Fn || !DataStruct || PackageOffset == -1 || NameOffset == -1)
		{
			LOG_WARN(LogDev, "Bosses: can't ask for the game's files (registry {}, function {}, struct {}).", Registry != nullptr, List.Fn != nullptr, DataStruct != nullptr);
			return Files;
		}

		struct FFound { void* Data = nullptr; int Num = 0, Max = 0; };
		auto Folder = UKismetStringLibrary::Conv_StringToName(std::wstring(Root.begin(), Root.end()).c_str());
		List.Set<int>("PackagePath", Folder.ComparisonIndex.Value).Set<bool>("bRecursive", true).Call(Registry);
		auto Found = List.Get<FFound>("OutAssetData");
		int Size = DataStruct->GetPropertiesSize();
		static Animals26::FReader Reader;

		for (int i = 0; Found.Data && i < Found.Num && i < 4000; ++i)
		{
			uint32 Package = 0, Asset = 0; // names are 4 bytes in this exe

			if (!Animals26::Read((uint8*)Found.Data + (size_t)i * Size + PackageOffset, &Package, 4) || !Animals26::Read((uint8*)Found.Data + (size_t)i * Size + NameOffset, &Asset, 4))
				break;

			std::string PackageName = Reader.GetName(Package), AssetName = Reader.GetName(Asset);

			if (PackageName.starts_with("/") && !AssetName.empty())
				Files.push_back({ PackageName, AssetName });
		}

		return Files;
	}

	// Who there is. Before anybody joins.
	inline void FindSpawners()
	{
		for (std::string Root : { "/PaprikaBosses", "/PaprikaGuards", "/PaprikaStronghold", "/TakedownMedallion" })
		{
			auto Files = ListFiles(Root);
			std::string Names;

			for (auto& [Package, Asset] : Files)
			{
				if (Package.find("_Generated_") == std::string::npos && Names.size() < 6000)
					Names += " " + Package.substr((std::min)(Root.size(), Package.size()));

				auto Short = Package.substr(Package.rfind('/') + 1);

				if (!Animals26::Has(Short, { "AIBSD", "SpawnerData", "SpawnData" }) || Animals26::Has(Short, { "Component", "List", "Table", "Modifier" }))
					continue;

				auto Path = Package + "." + Short + "_C";

				if (std::any_of(Spawners.begin(), Spawners.end(), [&](const FSpawner& Known) { return Known.Path == Path; }))
					continue;

				FSpawner Spawner{ Path, Short, GetWords(Short) };
				Spawner.bBoss = HasWord(Spawner.Words, { "boss" }) || Root == "/PaprikaBosses" && !HasWord(Spawner.Words, { "guard", "hench", "minion" });
				Spawners.push_back(Spawner);
			}

			LOG_INFO(LogDev, "Bosses: {} has {} files:{}.", Root, Files.size(), Names); // to see who there is if these names don't fit
		}

		for (auto& Spawner : Spawners)
			LOG_INFO(LogDev, "Bosses: {} is a {}.", Spawner.Path, Spawner.bBoss ? "boss" : "guard");

		if (Spawners.empty())
			LOG_WARN(LogDev, "Bosses: no spawner was found, so there will be none.");
	}

	inline bool IsBoss(const std::string& SpawnerPath)
	{
		return std::any_of(Spawners.begin(), Spawners.end(), [&](const FSpawner& Spawner) { return Spawner.Path == SpawnerPath && Spawner.bBoss; });
	}

	// Which spawner a place's tag means, or nullptr.
	inline const FSpawner* FindFor(const std::string& Tag)
	{
		if (Tag.find("SpawnLocation") == std::string::npos && Tag.find("Boss") == std::string::npos && Tag.find("Guard") == std::string::npos)
			return nullptr;

		auto Words = GetWords(Tag.substr(Tag.rfind("SpawnLocation.") != std::string::npos ? Tag.rfind("SpawnLocation.") + 14 : 0));
		bool bBoss = HasWord(Words, { "boss" }), bGuard = HasWord(Words, { "guard", "hench" });
		const FSpawner* Best = nullptr;
		int BestScore = 0;

		for (auto& Spawner : Spawners)
		{
			if (bBoss && !Spawner.bBoss || bGuard && Spawner.bBoss)
				continue;

			int Score = Compare(Words, Spawner.Words);

			if (Score > BestScore)
			{
				BestScore = Score;
				Best = &Spawner;
			}
		}

		// Any guard will do for a place that is just for guards.
		if (!Best && bGuard)
		{
			std::vector<const FSpawner*> Guards;

			for (auto& Spawner : Spawners)
			{
				if (!Spawner.bBoss)
					Guards.push_back(&Spawner);
			}

			if (!Guards.empty())
				Best = Guards[rand() % Guards.size()];
		}

		return Best;
	}

	inline const std::string& GetClassName(AActor* Actor)
	{
		static std::unordered_map<UObject*, std::string> Names;
		auto [Found, bNew] = Names.try_emplace((UObject*)Actor->ClassPrivate);

		if (bNew)
			Found->second = ((UObject*)Actor->ClassPrivate)->GetName();

		return Found->second;
	}

	// BGA_Lock_Stronghold_Yacht_C > Yacht
	inline std::string GetStrongholdOf(const std::string& ClassName)
	{
		const std::string Start = "BGA_Lock_Stronghold_";

		if (!ClassName.starts_with(Start))
			return "";

		auto Name = ClassName.substr(Start.size());
		return Name.substr(0, Name.find('_'));
	}

	inline void FindStrongholds()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActor");

		if (!Class)
			return;

		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Name = Actors.at(i) ? GetStrongholdOf(GetClassName(Actors.at(i))) : std::string();

			if (Name.empty())
				continue;

			auto At = Actors.at(i)->GetActorLocation();

			if (std::any_of(Strongholds.begin(), Strongholds.end(), [&](const FStronghold& Known) { return Known.Name == Name && Vehicles26::Distance(Known.At, At) < StrongholdSize; }))
				continue;

			Strongholds.push_back({ Name, At });
			LOG_INFO(LogDev, "Bosses: the vault of {} is at {:.0f} {:.0f} {:.0f}.", Name, (double)At.X, (double)At.Y, (double)At.Z);
		}

		Actors.Free();
	}

	inline std::string GetNearestStronghold(const FVector& At)
	{
		std::string Name;
		double Best = StrongholdSize;

		for (auto& Stronghold : Strongholds)
		{
			if (double Distance = Vehicles26::Distance(Stronghold.At, At); Distance < Best)
			{
				Best = Distance;
				Name = Stronghold.Name;
			}
		}

		return Name;
	}

	inline bool HasBoss(const std::string& Stronghold)
	{
		return std::any_of(Bosses.begin(), Bosses.end(), [&](const FBoss& Boss) { return Boss.Stronghold == Stronghold; });
	}

	// Called for everyone that came (characters26.h).
	inline void OnArrived(AActor* Pawn, const std::string& SpawnerPath)
	{
		auto Found = std::find_if(Spawners.begin(), Spawners.end(), [&](const FSpawner& Spawner) { return Spawner.Path == SpawnerPath; });

		if (Found == Spawners.end() || !Found->bBoss)
			return;

		Bosses.push_back({ Pawn->InternalIndex, Vehicles26::GetSerial(Pawn), GetNearestStronghold(Pawn->GetActorLocation()) });
		LOG_INFO(LogDev, "Bosses: {} is the boss of {}.", Pawn->GetName(), Bosses.back().Stronghold.empty() ? "no vault we know" : Bosses.back().Stronghold);
	}

	inline const FBoss* FindBoss(int Index, int Serial)
	{
		for (auto& Boss : Bosses)
		{
			if (Boss.Index == Index && Boss.Serial == Serial)
				return &Boss;
		}

		return nullptr;
	}

	// A stronghold that a player has been near for a while and that still has no boss: who should it get?
	inline const FSpawner* FindMissing(const std::vector<FVector>& Players, const std::vector<std::string>& Used, double Reach, FStronghold*& Where)
	{
		for (auto& Stronghold : Strongholds)
		{
			bool bNear = std::any_of(Players.begin(), Players.end(), [&](const FVector& Player) { return Vehicles26::Distance(Player, Stronghold.At) < Reach; });

			if (Stronghold.bAsked || !bNear || HasBoss(Stronghold.Name))
				continue;

			if (!Stronghold.SeenAt)
				Stronghold.SeenAt = GetTickCount64();

			if (GetTickCount64() - Stronghold.SeenAt < 12000) // the places with tags come first
				continue;

			Stronghold.bAsked = true;
			auto Words = GetWords(Stronghold.Name);
			const FSpawner* Best = nullptr;
			int BestScore = -1;

			for (auto& Spawner : Spawners)
			{
				if (!Spawner.bBoss || std::find(Used.begin(), Used.end(), Spawner.Path) != Used.end())
					continue;

				if (int Score = Compare(Words, Spawner.Words); Score > BestScore)
				{
					BestScore = Score;
					Best = &Spawner;
				}
			}

			if (!Best)
				continue;

			LOG_INFO(LogDev, "Bosses: no place near the vault of {} names a boss, so it gets {}{}.", Stronghold.Name, Best->Name, BestScore > 0 ? "" : " (a guess)");
			Where = &Stronghold;
			return Best;
		}

		return nullptr;
	}

	inline UFortItemDefinition* GetCard(const std::string& Stronghold)
	{
		static std::unordered_map<std::string, UFortItemDefinition*> Known;

		if (Stronghold.empty())
			return nullptr;

		if (auto Found = Known.find(Stronghold); Found != Known.end())
			return Found->second;

		static auto GadgetClass = FindObject<UClass>(L"/Script/FortniteGame.FortGadgetItemDefinition");
		UFortItemDefinition* Card = nullptr;

		for (auto Object : GadgetClass ? GetAllObjectsOfClass(GadgetClass) : std::vector<UObject*>())
		{
			if (Object->GetName() == "AGID_Keycard_Stronghold_" + Stronghold)
				Card = (UFortItemDefinition*)Object;
		}

		if (Card)
		{
			((UObject*)Card)->AddToRoot();
			Known[Stronghold] = Card;
		}
		else
		{
			LOG_WARN(LogDev, "Bosses: the card of {} isn't loaded.", Stronghold);
		}

		return Card;
	}

	// A player uses a vault's lock. Its blueprint does the rest.
	inline void OnUse(AFortPlayerControllerAthena* Controller, AActor* Actor)
	{
		if (!Is2800() || !Actor)
			return;

		auto Name = GetStrongholdOf(GetClassName(Actor));
		auto Card = GetCard(Name);

		if (!Card || !Controller->GetWorldInventory())
			return;

		bool bHasCard = Controller->GetWorldInventory()->FindItemInstance(Card) != nullptr;
		LOG_INFO(LogDev, "Bosses: {} uses the lock of {} {} its card.", Controller->GetName(), Name, bHasCard ? "with" : "without");

		if (bHasCard)
			Opened.push_back({ Controller, Actor->GetActorLocation(), GetTickCount64() });
	}

	inline void OpenDoors()
	{
		static auto BuildingClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActor");
		static FishBots::FnCall IsSolid("/Script/Engine.Actor.GetActorEnableCollision"), SetSolid("/Script/Engine.Actor.SetActorEnableCollision");
		static FLogBudget Budget{ 30 };

		if (Opened.empty() || !BuildingClass || GetTickCount64() - Opened.front().At < 4000)
			return;

		// Again and again: the server unloads the map and loads it with a shut door.
		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BuildingClass);

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Door = Actors.at(i);

			if (!Door || !GetClassName(Door).starts_with("BGA_Vault_Door_PaprikaStronghold") || Door->IsActorBeingDestroyed())
				continue;

			auto At = Door->GetActorLocation();

			if (std::none_of(Opened.begin(), Opened.end(), [&](const FOpened& Vault) { return GetTickCount64() - Vault.At > 4000 && Vehicles26::Distance(Vault.Lock, At) < DoorReach; }))
				continue;

			if (!IsSolid.Reset().Call(Door) || !IsSolid.Get<bool>("ReturnValue", false))
				continue;

			SetSolid.Reset().Set<bool>("bNewActorEnableCollision", false).Call(Door);

			if (Budget.Take())
				LOG_INFO(LogDev, "Bosses: {} was still solid, it lets everybody through now.", Door->GetName());
		}

		Actors.Free();
	}
}
