#pragma once

// 23.30 to 26.30: reality augments. The game's own functions for offering and granting them work on our server, but the one that
// rolls them is empty, and the blueprint that calls them at set times never does. So offer one from here: the first 100 seconds after the bus is done, then
// every 140 seconds (the rhythm of the timer on the player's screen), four in all. Off with -noaugments.

#include "reboot.h"
#include "animals26.h"
#include "bytecodedump26.h"
#include "finder.h"
#include "ActorComponent.h"
#include "Controller.h"
#include "FortGameStateAthena.h"
#include "GameplayStatics.h"
#include "DataTable.h"
#include "KismetStringLibrary.h"
#include "selftest.h"
#include <algorithm>
#include <map>
#include <set>
#include <string>

namespace Augments26
{
	constexpr int MaxOffers = 4;
	constexpr ULONGLONG FirstOffer = 100000, NextOffer = 140000; // ms

	struct FPlayer
	{
		int Index = -1;
		int Offers = 0;
		ULONGLONG CheckAt = 0; // whether an offer brought any choices
		int Filled = 0; // offers that got their choices
		int Failures = 0;
		std::set<std::string> Used; // offered to them before
	};

	inline UObject* GetPart(AActor* Actor, const wchar_t* Path)
	{
		auto Class = FindObject<UClass>(Path);
		return Actor && Class ? (UObject*)Actor->GetComponentByClass(Class) : nullptr;
	}

	struct FChoice // the game's own, 0x28 bytes
	{
		UObject* Augment = nullptr;
		uint64 Tags[4]{};
	};

	struct FChoices
	{
		void* Data = nullptr;
		int Num = 0, Max = 0;
	};

	inline bool IsAugment(UObject* Object)
	{
		static auto AugmentClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerAugmentItemDefinition");
		int Index = -1;

		if ((uint64)Object < 0x10000 || (uint64)Object > 0x7FFFFFFFFFFF || (uint64)Object % 8 || !Animals26::Read((uint8*)Object + 0xC, &Index, sizeof(Index)) || Index < 0)
			return false;

		if (GetObjectByIndex(Index) != Object)
			return false;

		return AugmentClass ? Object->IsA(AugmentClass) : Object->ClassPrivate->GetName().find("Augment") != std::string::npos;
	}

	// An augment the game may offer, as its path, so that only the ones we pick are loaded.
	struct FCandidate
	{
		std::string Path;
		float Weight = 0.f;
	};

	inline std::vector<FCandidate> Candidates;

	inline UStruct* GetRowStruct(UDataTable* Table)
	{
		static int Offset = FindOffsetStruct("/Script/Engine.DataTable", "RowStruct", false);
		return Offset == -1 ? nullptr : ((UObject*)Table)->Get<UStruct*>(Offset);
	}

	// Tables by the names in the game's list of files, since each season keeps its own under another name.
	inline std::vector<std::string> ListTables(const std::string& Root)
	{
		std::vector<std::string> Paths;
		static auto Helpers = FindObject<UObject>("/Script/AssetRegistry.Default__AssetRegistryHelpers");
		static int PackageOffset = FindOffsetStruct("/Script/CoreUObject.AssetData", "PackageName", false), NameOffset = FindOffsetStruct("/Script/CoreUObject.AssetData", "AssetName", false);
		static auto DataStruct = FindObject<UStruct>("/Script/CoreUObject.AssetData");
		SelfTest::Params Get("/Script/AssetRegistry.AssetRegistryHelpers.GetAssetRegistry"), List("/Script/AssetRegistry.AssetRegistry.GetAssetsByPath");
		auto Registry = Get.Call(Helpers) ? Get.Get<UObject*>("ReturnValue", nullptr) : nullptr;

		if (!Registry || !List.Fn || !DataStruct || PackageOffset == -1 || NameOffset == -1)
		{
			static FLogBudget Budget{ 1 };

			if (Budget.Take())
				LOG_WARN(LogDev, "Augments: can't ask for the game's files (registry {}, function {}, struct {}).", Registry != nullptr, List.Fn != nullptr, DataStruct != nullptr);

			return Paths;
		}

		auto Name = UKismetStringLibrary::Conv_StringToName(std::wstring(Root.begin(), Root.end()).c_str());
		List.Set<int>("PackagePath", Name.ComparisonIndex.Value).Set<bool>("bRecursive", true).Call(Registry);
		auto Found = List.Get<FChoices>("OutAssetData");
		int Size = DataStruct->GetPropertiesSize();

		for (int i = 0; Found.Data && i < Found.Num && i < 2000; ++i)
		{
			uint32 Package = 0, Asset = 0;

			if (!Animals26::Read((uint8*)Found.Data + (size_t)i * Size + PackageOffset, &Package, 4) || !Animals26::Read((uint8*)Found.Data + (size_t)i * Size + NameOffset, &Asset, 4))
				break;

			static Animals26::FReader Reader;
			std::string PackageName = Reader.GetName(Package), AssetName = Reader.GetName(Asset);

			if (PackageName.starts_with("/") && AssetName.find("Weight") != std::string::npos && AssetName.find("Modifi") == std::string::npos)
				Paths.push_back(PackageName + "." + AssetName);
		}

		LOG_INFO(LogDev, "Augments: {} has {} files, {} tables of weights.", Root, Found.Num, Paths.size());
		return Paths;
	}

	inline void ReadTable(UDataTable* Table)
	{
		auto RowStruct = GetRowStruct(Table);

		if (!RowStruct)
			return;

		std::string RowName = ((UObject*)RowStruct)->GetPathName();
		int WeightOffset = FindOffsetStruct(RowName, "BaseWeight", false);

		if (WeightOffset == -1)
			WeightOffset = FindOffsetStruct(RowName, "Weight", false);

		auto Size = (size_t)(std::min)(RowStruct->GetPropertiesSize(), 0x100);
		static Animals26::FReader Reader; // no objects: the rows are read without loading what they name
		int Rows = 0;

		for (auto& Pair : Table->GetRowMap())
		{
			auto Row = (uint8*)Pair.Second;
			std::set<std::string> Paths;

			if (!Row)
				continue;

			++Rows;
			Reader.Scan(Row, Size, 0, Paths);
			float Weight = 1.f;

			if (WeightOffset != -1)
				Animals26::Read(Row + WeightOffset, &Weight, sizeof(Weight));

			if (UObject* Direct = nullptr; Paths.empty())
			{
				for (size_t At = 0; At + 8 <= Size; At += 8)
				{
					if (Animals26::Read(Row + At, &Direct, sizeof(Direct)) && IsAugment(Direct))
						Paths.insert(Direct->GetPathName());
				}
			}

			for (auto& Path : Paths)
			{
				if (Weight > 0.f && std::none_of(Candidates.begin(), Candidates.end(), [&](const FCandidate& Known) { return Known.Path == Path; }))
					Candidates.push_back({ Path, Weight });
			}
		}

		LOG_INFO(LogDev, "Augments: {} has {} rows of {}, {} augments known now.", ((UObject*)Table)->GetPathName(), Rows, RowName, Candidates.size());
	}

	// What this season may offer: from the season's own table of weights, or else from the one for the game's bots.
	inline void FindCandidates()
	{
		static bool bDone = false;

		if (bDone)
			return;

		bDone = true;
		std::vector<std::string> Roots;

		if (Fortnite_Version >= 26)
			Roots = { "/HopscotchAugmentTables", "/HopscotchPlayerAugments" };
		else if (Fortnite_Version >= 25)
			Roots = { "/ChronoAugmentTables", "/ChronoPlayerAugments" };
		else if (Fortnite_Version >= 24)
			Roots = { "/RadicalPlayerAugmentTables", "/S24PlayerAugments" };

		Roots.push_back("/PlayerAugments");
		std::vector<std::string> Bots = { "/MusterPlayerAugments/DataTables/PhoebeAugmentsDataTable.PhoebeAugmentsDataTable" };

		if (Fortnite_Version >= 25)
			Bots.insert(Bots.begin(), "/ChronoPlayerAugments/DataTables/ChronoPhoebeAugmentsDataTable.ChronoPhoebeAugmentsDataTable");

		auto Load = [](const std::string& Path) {
			if (auto Table = LoadObject<UDataTable>(Path, UDataTable::StaticClass()))
				ReadTable(Table);
			else
				LOG_WARN(LogDev, "Augments: can't load {}.", Path);
		};

		if (Fortnite_Version >= 25 && Fortnite_Version < 26)
			Load("/ChronoAugmentTables/DataTables/ChronoAugmentsWeightTable.ChronoAugmentsWeightTable");

		for (auto& Root : Roots)
		{
			if (Candidates.size() >= 6)
				break;

			for (auto& Path : ListTables(Root))
				Load(Path);
		}

		// Any that the game itself has loaded.
		if (Candidates.size() < 6)
		{
			for (auto Table : GetAllObjectsOfClass(UDataTable::StaticClass()))
			{
				auto RowStruct = Table ? GetRowStruct((UDataTable*)Table) : nullptr;

				if (RowStruct && ((UObject*)RowStruct)->GetName().find("AugmentBaseWeight") != std::string::npos)
					ReadTable((UDataTable*)Table);
			}
		}

		for (auto& Path : Bots)
		{
			if (Candidates.size() < 6)
				Load(Path);
		}

		std::string Names;

		for (size_t i = 0; i < Candidates.size() && i < 150; ++i)
			Names += std::format(" {} ({:.2f})", Candidates[i].Path.substr(Candidates[i].Path.rfind('.') + 1), Candidates[i].Weight);

		LOG_INFO(LogDev, "Augments: can offer {}:{}.", Candidates.size(), Names);
	}

	inline UObject* PickCandidate(std::set<std::string>& Used)
	{
		static auto ObjectClass = FindObject<UClass>(L"/Script/CoreUObject.Object");

		for (int Try = 0; Try < 12; ++Try)
		{
			float Total = 0.f;

			for (auto& Candidate : Candidates)
				Total += Used.contains(Candidate.Path) ? 0.f : Candidate.Weight;

			if (Total <= 0.f)
				return nullptr;

			float Roll = Total * (float)(std::rand() % 10000) / 10000.f;

			for (auto& Candidate : Candidates)
			{
				if (Used.contains(Candidate.Path) || (Roll -= Candidate.Weight) >= 0.f)
					continue;

				Used.insert(Candidate.Path);
				auto Augment = LoadObject<UObject>(Candidate.Path, ObjectClass);

				if (IsAugment(Augment))
				{
					Augment->AddToRoot();
					return Augment;
				}

				Candidate.Weight = 0.f; // something else that the row names
				break;
			}
		}

		return nullptr;
	}

	// The game's own roll is empty in these exes: it always gives nothing. So pick here and hand the choices to the part that offers
	// them, which is all there.
	inline bool Fill(AController* Controller, UObject* Granting, std::set<std::string>& Used)
	{
		static auto SetFn = FindObject<UFunction>(L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem.AuthoritySetAvailableAugmentChoices");
		static auto ChoiceStruct = FindObject<UStruct>("/Script/PlayerAugmentsCodeRuntime.PlayerAugmentChoiceDatum");

		if (!SetFn || SetFn->GetPropertiesSize() != 0x10 || ChoiceStruct && ChoiceStruct->GetPropertiesSize() != sizeof(FChoice))
		{
			LOG_WARN(LogDev, "Augments: can't offer any (function {}, one choice {}).", SetFn ? SetFn->GetPropertiesSize() : -1, ChoiceStruct ? ChoiceStruct->GetPropertiesSize() : -1);
			return false;
		}

		FindCandidates();
		static FChoice Offer[2];
		int Count = 0;

		while (Count < 2)
		{
			auto Augment = PickCandidate(Used);

			if (!Augment)
				break;

			Offer[Count] = {};
			Offer[Count++].Augment = Augment;
		}

		if (!Count)
		{
			LOG_WARN(LogDev, "Augments: nothing to offer.");
			return false;
		}

		FChoices Choices{ Offer, Count, Count };
		Granting->ProcessEvent(SetFn, &Choices);
		std::string Names;

		for (int i = 0; i < Count; ++i)
			Names += " " + Offer[i].Augment->GetName();

		LOG_INFO(LogDev, "Augments: {} can choose from:{}.", Controller->GetName(), Names);
		return true;
	}

	// Once: which of the parts are there.
	inline void LogParts(AController* Controller)
	{
		static bool bDone = false;

		if (bDone)
			return;

		bDone = true;
		auto State = (AActor*)Controller->GetPlayerState();
		auto Name = [](UObject* Part) { return Part ? Part->GetName() : std::string("missing"); };
		auto System = GetPart(State, L"/Script/PlayerAugmentsCodeRuntime.FortBattleRoyalePlayerAugmentSystem");

		LOG_INFO(LogDev, "Augments: granting {}, rolling {}, persistence {}, player's list {}, timer {}.",
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem")),
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentDynamicRollPlayerComponent")),
			Name(GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_PlayerAugmentPersistence")),
			Name(GetPart(State, L"/Script/PlayerAugmentsCodeRuntime.FortPlayerStateComponent_PlayerAugmentSystem")), Name(System));

		if (System)
			BytecodeDump26::DumpClass(System); // its script has the real timer
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0, MatchStart = 0;
		static std::map<AActor*, FPlayer> Players;
		static bool bOff = std::string(GetCommandLineA()).find("-noaugments") != std::string::npos;
		auto Time = GetTickCount64();

		if (Fortnite_Version < 23 || Fortnite_Version >= 27 || bOff || Time < Next)
			return;

		Next = Time + 1000;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		if (!MatchStart && GameState->GetGamePhase() == EAthenaGamePhase::SafeZones)
			MatchStart = Time;

		static auto ControllerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ControllerClass);

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);

			if (!Controller || !Controller->GetPawn())
				continue;

			LogParts(Controller);

			if (!MatchStart || GameState->GetGamePhase() != EAthenaGamePhase::SafeZones)
				continue;

			auto Granting = GetPart(Controller, L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem");

			if (!Granting)
				continue;

			static int ChoicesOffset = Granting->GetOffset("ReplicatedAugmentChoices", false);
			static int PendingOffset = Granting->GetOffset("ReplicatedNumPendingAugmentsToGrant", false);
			auto& Player = Players[Controller];

			if (ChoicesOffset == -1 || PendingOffset == -1)
				continue;

			if (Player.Index != Controller->InternalIndex)
			{
				Player = {};
				Player.Index = Controller->InternalIndex;
			}

			int Choices = *(int*)((uint8*)Granting + ChoicesOffset + 8);
			int Pending = Granting->Get<uint8>(PendingOffset);

			if (Player.CheckAt && Time >= Player.CheckAt)
			{
				static FLogBudget Budget{ 4 };

				if (Budget.Take())
					LOG_INFO(LogDev, "Augments: {} has {} choices, {} to pick.", Controller->GetName(), Choices, Pending);

				Player.CheckAt = 0;

				// One at a time: the next one comes once this one is picked.
				if (!Choices && Player.Filled < Player.Offers && Player.Failures < 5)
				{
					if (Fill(Controller, Granting, Player.Used))
						++Player.Filled;
					else
						++Player.Failures;
				}

				if (Player.Filled < Player.Offers)
					Player.CheckAt = Time + 5000;
			}

			if (Player.Offers >= MaxOffers || Time - MatchStart < FirstOffer + NextOffer * Player.Offers)
				continue;

			static auto GrantFn = FindObject<UFunction>(L"/Script/PlayerAugmentsCodeRuntime.FortControllerComponent_AugmentGrantingSystem.AuthorityGrantNewAugment");

			if (!GrantFn)
				continue;

			++Player.Offers;
			Player.CheckAt = Time + 2000;
			LOG_INFO(LogDev, "Augments: offering number {} to {}.", Player.Offers, Controller->GetName());
			Granting->ProcessEvent(GrantFn);
		}

		Controllers.Free();
	}
}
