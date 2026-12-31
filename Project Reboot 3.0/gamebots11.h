#pragma once

// 11.50, 12.00, 12.61 and 13.40 (not tested yet): lets the game fill the match with its own bots instead of FishBots.
//
// The playlist brings its own bot mutator (BP_Phoebe_Mutator). In the first match it was alive but spawned nobody: it picks how
// many bots of which skill to spawn from the lobby's average matchmaking rating, and without Epic's matchmaking that is -99999
// ("MMR bracket is not valid"). We also spawned a second mutator, which the game refuses ("Bot Mutator already present!").
//
// So: no second mutator, and the game's own test switch gives it a rating. If the game still hasn't spawned a bot a while after the
// first player joined, we ask its mutator for them one by one (FortAthenaMutator_Bots.SpawnBot). If that fails too, FishBots runs.
// What the bots do is logged ("Game bots:"), to learn from for the later builds.

#include "ai.h"
#include "fishbots.h"
#include "FortServerBotManagerAthena.h"
#include "nav11.h"
#include "walk11.h"
#include "fight11.h"
#include "oldbuilds.h"
#include "testmode.h"
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace GameBots11
{
	inline bool bEnabled = true;
	inline bool bGaveUp = false;

	inline float WarmupSeconds = 75.f;     // From the first player to the bus.
	inline float QuickSpawnAfterSeconds = 5.f; // No bots from the game by then: its test switch for a fixed number of bots.
	inline float AskAfterSeconds = 10.f;   // Still none: ask for them ourselves.
	inline float AsksPerSecond = 4.f;
	inline float GetWarmupSeconds() { return WarmupSeconds + (std::max)(0, FishBots::MaxBots - FishBots::UsualBots) / AsksPerSecond; } // A raised bot cap takes longer.

	inline bool IsActive() { return bEnabled && !bGaveUp && UsesGameBots(); }

	struct FNewBot
	{
		AController* Controller = nullptr;
		int Index = -1;
		float StartTime = 0.f;
	};

	struct FTold { int Index = -1, Phase = -1, Step = -1; }; // The last phase and step a bot heard about.

	// A bot that was alive at the last look, to notice its death.
	struct FAlive
	{
		int Index = -1, PawnIndex = -1, StateIndex = -1;
		AFortPlayerPawnAthena* Pawn = nullptr;
		AFortPlayerStateAthena* State = nullptr;
		FVector Place;
	};

	// A bot's trip with the bus.
	struct FRide
	{
		int Index = -1;
		bool bIn = false, bJumped = false, bLanded = false, bGoal = false;
		float JumpAt = 0.f, JumpedAt = 0.f, NextKeys = 0.f;
		double Nearest = 1e18; // of the bus to its goal, so far
		FVector Goal;
	};

	// The last hit on a bot, for the kill and its line in the kill feed.
	struct FHit
	{
		AFortPawn* Shooter = nullptr;
		UObject* Weapon = nullptr;
		int PawnIndex = -1, ShooterIndex = -1, WeaponIndex = -1;
		float Time = 0.f;
	};

	struct FMatch
	{
		UObject* World = nullptr;
		UObject* Mutator = nullptr;
		float FirstPlayerTime = -1.f, NextLook = 0.f, NextLog = 0.f, NextAsk = 0.f, LastTick = 0.f;
		int Asked = 0, Made = 0, MostBots = 0;
		bool bBusAsked = false, bAsking = false;
		int QuickSpawnStep = 0, Started = 0, Linked = 0;
		bool bDescribed = false;
		int TellLogs = 0, InventoryLogs = 0, PartLogs = 0, BoardLogs = 0;
		float NextLink = 0.f;
		std::map<AActor*, FTold> Told;
		std::vector<FNewBot> Waiting; // Made, but their behaviour tree hasn't been started yet.
		std::map<AActor*, FVector> LastPlaces;
		std::map<AActor*, FAlive> Alive;
		std::map<AActor*, FHit> Hits; // by the body that was hit
		int HitLogs = 0;
		std::map<AActor*, FRide> Rides;
		float NextRide = 0.f;
		int RideLogs = 0, LandLogs = 0, NameLogs = 0, ViewLogs = 0;
		float NextViewLook = 0.f, NextViewLog = 0.f;
		std::map<AActor*, int> Named; // and its object index + 1
		float NextDeathLook = 0.f;
		int DeathLogs = 0;
		int LootPartLogs = 0;
		std::optional<EAthenaGamePhaseStep> StormStep; // while the storm ran
		int EarlyEnds = 0;
	};

	inline FMatch Match;

	inline void GiveUp(const std::string& Why)
	{
		bGaveUp = true;
		FishBots::bGameRunsBots = false;

		// FishBots puts plain bot controllers in the match, and on this build those come without a player state unless asked for.
		if (auto Default = AFortAthenaAIBotController::StaticClass() ? AFortAthenaAIBotController::StaticClass()->CreateDefaultObject() : nullptr)
		{
			if (auto Property = Default->GetProperty("bWantsPlayerState", false))
				Default->SetBitfieldValue(Default->GetOffset("bWantsPlayerState", false), GetFieldMask(Property), true);
		}

		LOG_WARN(LogBots, "Game bots: {}; using FishBots instead.", Why);
	}

	inline void RunCommand(const std::wstring& Command)
	{
		UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), Command.c_str(), nullptr);
	}

	// The commands had no effect in the first test (the rating was still -99999), and the game's config sets the switch to 0 each time
	// a map loads. So what they stand for is set as well, again and again until the game has read it.
	inline void ForceRating()
	{
		auto On = (uint8*)RvaOnBuild(11.50, 0x7283793);
		auto Rating = (int*)RvaOnBuild(11.50, 0x6C00770);
		static FLogBudget Budget{ 10 };

		if (!On || !Rating || (*On && *Rating == 1100))
			return;

		if (Budget.Take())
			LOG_INFO(LogBots, "Game bots: the rating switch was {} and the rating {}; now 1 and 1100.", (int)*On, *Rating);

		*On = 1;
		*Rating = 1100;
	}

	// The game's own switches for testing its bot spawner. Needed before the map loads: the mutator reads them when it starts.
	inline void SetSwitches()
	{
		if (!IsActive())
			return;

		FishBots::bGameRunsBots = true;
		Nav11::Prepare();

		RunCommand(L"Phoebe.OverrideMMRValue 1100");
		RunCommand(L"Phoebe.OverrideMMR 1");
		RunCommand(std::format(L"Phoebe.MaxSpawnAmount {}", (std::max)(1, FishBots::MaxBots)));

		ForceRating();
	}

	inline UObject* FindMutator()
	{
		static auto Class = AFortAthenaMutator_Bots::StaticClass();

		if (!Class)
			return nullptr;

		auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
		UObject* First = All.Num() > 0 ? All.at(0) : nullptr;
		All.Free();
		return First;
	}

	inline UObject* OurManager = nullptr; // Only compared, never used.

	// Instead of SetupServerBotManager: the manager without a mutator of our own.
	inline void Setup()
	{
		static auto ManagerClass = FindObject<UClass>(L"/Script/FortniteGame.FortServerBotManagerAthena");
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());

		if (!GameMode || !ManagerClass)
			return;

		SetSwitches();
		auto& Manager = GameMode->GetServerBotManager();
		bool bGameMadeIt = Manager && Manager != OurManager;

		if (!Manager)
			Manager = (UFortServerBotManagerAthena*)UGameplayStatics::SpawnObject(ManagerClass, GameMode);

		if (!bGameMadeIt)
			OurManager = Manager;

		if (!Manager)
		{
			GiveUp("could not make the bot manager");
			return;
		}

		auto Fill = [&](const char* Name, UObject* Value)
		{
			int Offset = Manager->GetOffset(Name, false);

			if (Offset != -1 && Value && !Manager->Get<UObject*>(Offset))
				Manager->Get<UObject*>(Offset) = Value;
		};

		auto Mutator = FindMutator();
		Fill("CachedGameMode", GameMode);
		Fill("CachedGameState", GameMode->GetGameState());
		Fill("CachedBotMutator", Mutator);
		LOG_INFO(LogBots, "Game bots: bot manager ready (made by {}), the game's mutator is {}.", bGameMadeIt ? "the game" : "us", Mutator ? Mutator->GetFullName() : "not there yet");
	}

	inline void DescribeStepFunctions();

	// The mutator arrives with the playlist, some time after Setup.
	inline void LookForMutator()
	{
		auto Mutator = FindMutator();

		if (!Mutator || Mutator == Match.Mutator)
			return;

		Match.Mutator = Mutator;
		BotMutator = (AFortAthenaMutator_Bots*)Mutator; // For the hook on the bot manager's SpawnBot (12.61), which makes henchmen with it.
		LOG_INFO(LogBots, "Game bots: the game's mutator is {}.", Mutator->GetFullName());
		Setup();

		OldBuilds::DumpFields(Mutator->ClassPrivate, { "" });
		OldBuilds::DumpFields(FindObject<UClass>(L"/Script/FortniteGame.FortServerBotManagerAthena"), { "" });
		OldBuilds::DumpFields(AFortAthenaAIBotController::StaticClass(), { "" });
		DescribeStepFunctions();
	}

	inline int CountPlayers()
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		return GameMode ? GameMode->GetAlivePlayers().Num() : 0;
	}

	inline UClass* GetPawnClass()
	{
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		return LoadObject<UClass>(L"/Game/Athena/AI/Phoebe/BP_PlayerPawn_Athena_Phoebe.BP_PlayerPawn_Athena_Phoebe_C", BlueprintClass);
	}

	inline UObject* ReadObject(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		return Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
	}

	inline std::string NameAt(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		auto Value = Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
		return Offset == -1 ? "no such field" : Value ? Value->GetName() : "none";
	}

	// Fills an empty object field. Returns what was found there, for the log.
	inline std::string FillField(UObject* Object, const char* Field, UObject* Value)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;

		if (Offset == -1)
			return std::string(" ") + Field + " doesn't exist;";

		auto& Current = Object->Get<UObject*>(Offset);

		if (Current)
			return "";

		Current = Value;
		return std::string(" ") + Field + (Value ? " was empty, filled;" : " is empty;");
	}

	// Which empty skill set of an evaluator belongs to which of the controller's: "LootingSkillSet" and "CacheLootingSkillSet".
	struct FSkillLink { std::string Name; int PartOffset = -1, ControllerOffset = -1; };

	inline std::string SkillStem(std::string Name)
	{
		if (!Name.ends_with("SkillSet"))
			return "";

		Name.resize(Name.size() - 8);

		if (Name.ends_with("Digested"))
			Name.resize(Name.size() - 8);

		for (std::string Start : { "Cached", "Cache" })
		{
			if (Name.starts_with(Start))
				return Name.substr(Start.size());
		}

		return Name;
	}

	inline std::vector<std::pair<std::string, int>> GetSkillFields(UClass* Class)
	{
		std::vector<std::pair<std::string, int>> Fields;

		for (; Class; Class = (UClass*)Class->GetSuperStruct())
		{
			for (auto Field = *(void**)(__int64(Class) + Offsets::Children); Field; Field = GetNext(Field))
			{
				if (OldBuilds::KindOf(Field) != "ObjectProperty")
					continue;

				auto Name = GetFNameOfProp(Field)->ToString();

				if (!SkillStem(Name).empty())
					Fields.push_back({ Name, *(int*)(__int64(Field) + Offsets::Offset_Internal) });
			}
		}

		return Fields;
	}

	inline std::string FillSkillSets(UObject* Part, AController* Controller)
	{
		static std::map<std::pair<UClass*, UClass*>, std::vector<FSkillLink>> Known;
		auto Key = std::make_pair((UClass*)Part->ClassPrivate, (UClass*)Controller->ClassPrivate);
		auto Found = Known.find(Key);

		if (Found == Known.end())
		{
			std::vector<FSkillLink> Links;
			auto Ours = GetSkillFields(Key.second);

			for (auto& [Name, Offset] : GetSkillFields(Key.first))
			{
				FSkillLink Link{ Name, Offset, -1 };

				for (auto& [OurName, OurOffset] : Ours)
				{
					if (SkillStem(OurName) == SkillStem(Name))
						Link.ControllerOffset = OurOffset;
				}

				Links.push_back(Link);
			}

			Found = Known.emplace(Key, Links).first;
		}

		std::string Text;

		for (auto& Link : Found->second)
		{
			auto& Current = Part->Get<UObject*>(Link.PartOffset);

			if (Current)
				continue;

			Current = Link.ControllerOffset != -1 ? Controller->Get<UObject*>(Link.ControllerOffset) : nullptr;
			Text += " " + Link.Name + (Current ? " was empty, filled;" : Link.ControllerOffset != -1 ? " is empty, the bot has none;" : " is empty, the bot has no such field;");
		}

		return Text;
	}

	// What a bot knows about the match it reads from its blackboard. The game writes the phase and the step there whenever they change
	// (OnGamePhaseChanged and OnGamePhaseStepChanged), but a bot made in the middle of a phase only hears about the next one, and the
	// step is only written if the safe zone interface comes with it. So each bot with a brain is told both itself.
	inline void TellBot(AController* Controller)
	{
		static FishBots::FnCall Phase("/Script/FortniteGame.FortAthenaAIBotController.OnGamePhaseChanged");
		static FishBots::FnCall Step("/Script/FortniteGame.FortAthenaAIBotController.OnGamePhaseStepChanged");
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !ReadObject(Controller, "BrainComponent"))
			return;

		int NewPhase = (int)GameState->GetGamePhase(), NewStep = (int)GameState->GetGamePhaseStep();
		auto& Told = Match.Told[Controller];

		if (Told.Index == Controller->InternalIndex && Told.Phase == NewPhase && Told.Step == NewStep)
			return;

		Told = { Controller->InternalIndex, NewPhase, NewStep };

		TScriptInterface<UFortSafeZoneInterface> SafeZone{};
		SafeZone.ObjectPointer = GameState;
		SafeZone.InterfacePointer = Addresses::GetInterfaceAddress && UFortSafeZoneInterface::StaticClass() ? GameState->GetInterfaceAddress(UFortSafeZoneInterface::StaticClass()) : nullptr;

		if (Match.TellLogs < 6)
		{
			++Match.TellLogs;
			LOG_INFO(LogBots, "Game bots: telling {} about phase {}, step {} (functions {} {}, interface {}).", Controller->GetName(), NewPhase, NewStep, Phase.IsValid(), Step.IsValid(), SafeZone.InterfacePointer != nullptr);
		}

		Phase.Reset().Set<uint8>("GamePhase", (uint8)NewPhase).Call(Controller);
		Step.Reset().Set("SafeZoneInterface", SafeZone).Set<uint8>("GamePhaseStep", (uint8)NewStep).Call(Controller);
	}

	// The game says "condition failed: Inventory" once for every bot: they come without one, so they have nothing to hold either.
	inline void GiveInventory(AController* Controller)
	{
		static auto InventoryClass = FindObject<UClass>(L"/Script/FortniteGame.FortInventory");
		int Offset = Controller->GetOffset("Inventory", false);

		if (Offset == -1 || !InventoryClass || Controller->Get<AFortInventory*>(Offset))
			return;

		auto Inventory = GetWorld()->SpawnActor<AFortInventory>(InventoryClass, FTransform{}, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn, false, Controller));

		if (!Inventory)
			return;

		Inventory->GetInventoryType() = EFortInventoryType::World;
		Controller->Get<AFortInventory*>(Offset) = Inventory;

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto& StartingItems = GameMode->GetStartingItems();

		for (int i = 0; i < StartingItems.Num(); ++i)
		{
			auto& StartingItem = StartingItems.at(i, FItemAndCount::GetStructSize());
			Inventory->AddItem(StartingItem.GetItem(), nullptr, StartingItem.GetCount());
		}

		if (!Inventory->GetPickaxeInstance())
		{
			if (auto Pickaxe = LoadObject<UFortWeaponItemDefinition>(L"/Game/Athena/Items/Weapons/WID_Harvest_Pickaxe_Athena_C_T01.WID_Harvest_Pickaxe_Athena_C_T01"))
				Inventory->AddItem(Pickaxe, nullptr, 1);
		}

		Inventory->Update();

		auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());
		auto Pickaxe = Inventory->GetPickaxeInstance();

		if (Pawn && Pickaxe)
			Pawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)Pickaxe->GetItemEntry()->GetItemDefinition(), Pickaxe->GetItemEntry()->GetItemGuid());

		if (++Match.InventoryLogs <= 3 || Match.InventoryLogs % 25 == 0)
			LOG_INFO(LogBots, "Game bots: gave {} an inventory (number {}), holding {}.", Controller->GetName(), Match.InventoryLogs, Pawn && Pawn->GetCurrentWeapon() ? Pawn->GetCurrentWeapon()->GetName() : "nothing");
	}

	// The list on the controller only holds some of a bot's evaluators (Warmup, PlayEmote, MeleeAttack). The one for looting, which
	// complained about its links, isn't in it, so look through all objects.
	inline void LinkAllParts()
	{
		static auto PartClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAIBotEvaluator");
		static auto DefaultFlag = 0x10; // RF_ClassDefaultObject
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto Manager = GameMode ? (UObject*)GameMode->GetServerBotManager() : nullptr;

		if (!PartClass || !Manager || !ChunkedObjects)
			return;

		int Parts = 0, Filled = 0, Unowned = 0;
		auto Phase = Cast<AFortGameStateAthena>(GetWorld()->GetGameState())->GetGamePhase();
		std::map<std::string, int> Kinds;
		std::string Text;

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Part = GetObjectByIndex(i);

			if (!Part || !Part->ClassPrivate || (Part->ObjectFlags & DefaultFlag) || !Part->IsA(PartClass))
				continue;

			++Parts;
			++Kinds[Part->ClassPrivate->GetName()];
			auto Controller = (AController*)ReadObject(Part, "CachedBotController");

			if (!Controller)
			{
				for (auto Outer = Part->OuterPrivate; Outer && !Controller; Outer = Outer->OuterPrivate)
				{
					if (Outer->IsA(AFortAthenaAIBotController::StaticClass()))
						Controller = (AController*)Outer;
				}
			}

			if (!Controller)
			{
				if (++Unowned <= 3)
					Text += std::format(" [no owner: {}]", Part->GetPathName());

				continue;
			}

			// Not every evaluator has every link; "doesn't exist" isn't worth a line here.
			auto Result = FillField(Part, "CachedServerManager", Manager) + FillField(Part, "CachedBotController", Controller) + FillField(Part, "CachedOwnerComp", ReadObject(Controller, "BrainComponent")) + FillSkillSets(Part, Controller);

			// The game says one of these is missing for every bot ("condition failed: ... LootingSkillSet"). Which one, and is it still, later?
			if (Phase > EAthenaGamePhase::Aircraft && Match.LootPartLogs < 5 && Part->ClassPrivate->GetName() == "FortAthenaAIBotEvaluator_Loot")
			{
				++Match.LootPartLogs;
				LOG_INFO(LogBots, "Game bots: looting part of {}: owner {}, controller {}, manager {}, skill set {}.{}", Controller->GetName(), NameAt(Part, "CachedOwnerComp"), NameAt(Part, "CachedBotController"),
					NameAt(Part, "CachedServerManager"), NameAt(Part, "LootingSkillSet"), Result);
			}

			if (Result.find("filled") == std::string::npos)
				continue;

			if (++Filled <= 3)
				Text += " [" + Part->GetPathName() + ":" + Result + "]";
		}

		if (Match.PartLogs >= 12 || (Match.PartLogs >= 4 && !Filled))
			return;

		++Match.PartLogs;

		for (auto& [Name, Count] : Kinds)
			Text += std::format(" {} x{}", Name, Count);

		LOG_INFO(LogBots, "Game bots: {} evaluators in all, {} filled by us, {} without an owner.{}", Parts, Filled, Unowned, Text);
	}

	// Everything on one bot's blackboard, to see what its tree decides on.
	inline void LogBlackboard(AController* Controller)
	{
		static FishBots::FnCall GetEnum("/Script/AIModule.BlackboardComponent.GetValueAsEnum"), GetBool("/Script/AIModule.BlackboardComponent.GetValueAsBool"),
			GetInt("/Script/AIModule.BlackboardComponent.GetValueAsInt"), GetFloat("/Script/AIModule.BlackboardComponent.GetValueAsFloat"), GetObject("/Script/AIModule.BlackboardComponent.GetValueAsObject");
		static auto EntryStruct = FindObject<UStruct>(L"/Script/AIModule.BlackboardEntry");
		static int NameOffset = FindOffsetStruct("/Script/AIModule.BlackboardEntry", "EntryName", false), KeyOffset = FindOffsetStruct("/Script/AIModule.BlackboardEntry", "KeyType", false);

		auto Board = ReadObject(Controller, "Blackboard");
		auto Asset = ReadObject(Board, "BlackboardAsset");

		if (!Board || !Asset || !EntryStruct || NameOffset == -1 || KeyOffset == -1)
		{
			LOG_INFO(LogBots, "Game bots: {} has {}.", Controller->GetName(), !Board ? "no blackboard" : !Asset ? "a blackboard without an asset" : "a blackboard we can't read");
			return;
		}

		int Size = EntryStruct->GetPropertiesSize();
		std::string Text;

		for (int Depth = 0; Asset && Depth < 5; ++Depth, Asset = ReadObject(Asset, "Parent"))
		{
			int KeysOffset = Asset->GetOffset("Keys", false);

			if (KeysOffset == -1)
				break;

			auto& Keys = Asset->Get<TArray<uint8>>(KeysOffset); // Only its start and length are used.

			for (int i = 0; i < Keys.Num() && i < 300; ++i)
			{
				auto Entry = (uint8*)Keys.Data + i * Size;
				auto Name = *(FName*)(Entry + NameOffset);
				auto Key = *(UObject**)(Entry + KeyOffset);
				auto Kind = Key && Key->ClassPrivate ? Key->ClassPrivate->GetName() : std::string();
				std::string Value;

				auto Ask = [&](FishBots::FnCall& Call) -> FishBots::FnCall& { Call.Reset().Set("KeyName", Name).Call(Board); return Call; };

				if (Kind.ends_with("_Enum") || Kind.ends_with("_NativeEnum"))
					Value = std::to_string((int)Ask(GetEnum).Get<uint8>("ReturnValue", 0));
				else if (Kind.ends_with("_Bool"))
					Value = Ask(GetBool).Get<bool>("ReturnValue", false) ? "true" : "false";
				else if (Kind.ends_with("_Int"))
					Value = std::to_string(Ask(GetInt).Get<int>("ReturnValue", 0));
				else if (Kind.ends_with("_Float"))
					Value = std::format("{:.1f}", Ask(GetFloat).Get<float>("ReturnValue", 0.f));
				else if (Kind.ends_with("_Object"))
				{
					auto Object = Ask(GetObject).Get<UObject*>("ReturnValue", nullptr);
					Value = Object ? Object->GetName() : "none";
				}
				else
					continue;

				if (Value != "0" && Value != "false" && Value != "none" && Value != "0.0")
					Text += " " + Name.ToString() + "=" + Value;
				else if (Match.BoardLogs == 0)
					Text += " (" + Name.ToString() + "=" + Value + ")";
			}
		}

		++Match.BoardLogs;
		LOG_INFO(LogBots, "Game bots: blackboard of {}:{}", Controller->GetName(), Text.empty() ? " all empty" : Text);
	}

	// The full name of a blackboard key, by a part of it. The same for all bots.
	inline FName* FindKey(UObject* Board, const std::string& Part)
	{
		static std::map<std::string, FName> Known;
		static auto EntryStruct = FindObject<UStruct>(L"/Script/AIModule.BlackboardEntry");
		static int NameOffset = FindOffsetStruct("/Script/AIModule.BlackboardEntry", "EntryName", false);
		auto Found = Known.find(Part);

		if (Found != Known.end())
			return &Found->second;

		auto Asset = ReadObject(Board, "BlackboardAsset");

		for (int Depth = 0; Asset && EntryStruct && NameOffset != -1 && Depth < 5; ++Depth, Asset = ReadObject(Asset, "Parent"))
		{
			int KeysOffset = Asset->GetOffset("Keys", false);

			if (KeysOffset == -1)
				break;

			auto& Keys = Asset->Get<TArray<uint8>>(KeysOffset); // Only its start and length are used.

			for (int i = 0; i < Keys.Num() && i < 300; ++i)
			{
				auto Name = *(FName*)((uint8*)Keys.Data + i * EntryStruct->GetPropertiesSize() + NameOffset);

				if (Name.ToString().ends_with(Part))
					return &Known.emplace(Part, Name).first->second;
			}
		}

		static std::map<std::string, bool> Told;

		if (!Told[Part])
		{
			Told[Part] = true;
			LOG_WARN(LogBots, "Game bots: no blackboard key ends with {}.", Part);
		}

		return nullptr;
	}

	inline void SetKey(AController* Controller, const char* Part, bool Value)
	{
		static FishBots::FnCall Call("/Script/AIModule.BlackboardComponent.SetValueAsBool");
		auto Board = ReadObject(Controller, "Blackboard");
		auto Key = Board ? FindKey(Board, Part) : nullptr;

		if (Key && Call.IsValid())
			Call.Reset().Set("KeyName", *Key).Set("BoolValue", Value).Call(Board);
	}

	// The game seats players on the bus, and leaves out controllers that aren't a player's. A bot decides by itself where it wants to
	// land (its "JumpOffBus" part), as long as its blackboard says that it is on the bus. So we say that, carry its hidden body
	// along, and let it jump where the bus comes closest to that place, or at a random moment if it has none.
	inline void TickBus(float Time, EAthenaGamePhase Phase)
	{
		static FishBots::FnCall GetVector("/Script/AIModule.BlackboardComponent.GetValueAsVector");
		auto Bus = FishBots::GetAircraft();

		if (Bus && Bus->IsActorBeingDestroyed())
			Bus = nullptr;

		if (!Bus && Match.Rides.empty())
			return;

		static int StartOffset = Bus ? Bus->GetOffset("DropStartTime", false) : -1, EndOffset = Bus ? Bus->GetOffset("DropEndTime", false) : -1;
		float DropStart = Bus && StartOffset != -1 ? Bus->Get<float>(StartOffset) : 0.f, DropEnd = Bus && EndOffset != -1 ? Bus->Get<float>(EndOffset) : 0.f;

		if (DropEnd <= DropStart || DropStart > Time + 120.f || DropEnd < Time - 300.f) // not this clock
		{
			DropStart = Match.Rides.empty() ? Time + 5.f : Time;
			DropEnd = DropStart + 30.f;
		}

		auto Place = Bus ? Bus->GetActorLocation() : FVector();
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());
		int Riding = 0, Jumped = 0, Landed = 0, Goals = 0;

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);
			auto Pawn = Controller && !Controller->IsActorBeingDestroyed() ? Cast<AFortPlayerPawnAthena>(Controller->GetPawn()) : nullptr;

			if (!Pawn || Pawn->IsActorBeingDestroyed() || Pawn->GetHealth() <= 0.f || !Nav11::IsReady(Controller) || Nav11::IsGuard(Controller))
				continue;

			auto& Ride = Match.Rides[Controller];
			FishBots::Bot Bot; // only for the shared helper
			Bot.PlayerState = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());

			if (Ride.Index != Controller->InternalIndex)
			{
				Ride = {};
				Ride.Index = Controller->InternalIndex;

				if (!Bus || Phase != EAthenaGamePhase::Aircraft) // too late for this one
				{
					Ride.bJumped = Ride.bLanded = true;
					continue;
				}

				Ride.bIn = true;
				Ride.JumpAt = DropStart + FishBots::RandomRange(0.05f, 0.95f) * (DropEnd - DropStart);
				Pawn->SetCanBeDamaged(false);
				FishBots::Native::SetHidden(Pawn, true);
				FishBots::SetBotInAircraft(&Bot, true);
			}

			if (Ride.bIn)
			{
				if (Time >= Ride.NextKeys)
				{
					Ride.NextKeys = Time + 1.f;
					SetKey(Controller, "Global_IsInBus", true);
				}

				auto Board = ReadObject(Controller, "Blackboard");
				auto Key = Board ? FindKey(Board, "JumpOffBus_Destination") : nullptr;

				if (Key && GetVector.IsValid())
				{
					GetVector.Reset().Set("KeyName", *Key).Call(Board);
					auto Goal = GetVector.Get<FVector>("ReturnValue", FVector());

					// An empty key is the largest number there is, or zero.
					if (std::abs(Goal.X) < 500000 && std::abs(Goal.Y) < 500000 && (Goal.X != 0 || Goal.Y != 0))
					{
						if (!Ride.bGoal && Match.RideLogs++ < 10)
							LOG_INFO(LogBots, "Game bots: {} wants to land at {:.0f} {:.0f} {:.0f}.", Controller->GetName(), (double)Goal.X, (double)Goal.Y, (double)Goal.Z);

						Ride.bGoal = true;
						Ride.Goal = Goal;
					}
				}

				double Distance = Ride.bGoal && Bus ? FishBots::Dist2D(Place, Ride.Goal) : 0.0;
				bool bPassed = Ride.bGoal && Distance > Ride.Nearest + 500.0;
				Ride.Nearest = (std::min)(Ride.Nearest, Ride.bGoal && Bus ? Distance : 1e18);

				if (Bus && Time < DropEnd - 0.5f && Phase == EAthenaGamePhase::Aircraft && (Time < DropStart + 0.5f || (Ride.bGoal ? !bPassed : Time < Ride.JumpAt)))
				{
					auto Under = Place;
					Under.Z -= 1000;
					Pawn->TeleportTo(Under, FRotator());
					++Riding;
					continue;
				}

				Ride.bIn = false;
				Ride.bJumped = true;
				Ride.JumpedAt = Time;

				if (Bus)
				{
					auto Under = Place;
					Under.Z -= 700;
					Pawn->TeleportTo(Under, FRotator());
				}

				FishBots::Native::SetHidden(Pawn, false);
				Pawn->SetCanBeDamaged(true);
				FishBots::SetBotInAircraft(&Bot, false);
				bool bDives = FishBots::Native::BeginSkydiving(Pawn);
				Walk11::StartDrop(Controller, Bus ? Place : Pawn->GetActorLocation(), Ride.bGoal ? &Ride.Goal : nullptr);
				SetKey(Controller, "Global_IsInBus", false);
				SetKey(Controller, "HasEverJumpedFromBusKey", true);

				if (Match.RideLogs++ < 20)
				{
					LOG_INFO(LogBots, "Game bots: {} jumps at {:.0f} {:.0f} {:.0f} ({}, {:.0f} from its goal), skydiving {}, movement mode {}.", Controller->GetName(), (double)Place.X, (double)Place.Y, (double)Place.Z,
						Ride.bGoal ? "has a goal" : "no goal", Distance, bDives, (int)FishBots::Native::GetMovementMode(Pawn));
				}
			}

			if (Ride.bJumped && !Ride.bLanded && (Time > Ride.JumpedAt + 3.f && FishBots::Native::GetMovementMode(Pawn) == 1 || Time > Ride.JumpedAt + 120.f))
			{
				Ride.bLanded = true;
				SetKey(Controller, "HasEverJumpedFromBusAndLandedKey", true);

				if (Match.LandLogs++ < 10)
				{
					auto At = Pawn->GetActorLocation();
					LOG_INFO(LogBots, "Game bots: {} landed at {:.0f} {:.0f} {:.0f} after {:.0f}s.", Controller->GetName(), (double)At.X, (double)At.Y, (double)At.Z, Time - Ride.JumpedAt);
				}
			}

			Riding += Ride.bIn;
			Jumped += Ride.bJumped;
			Landed += Ride.bLanded;
			Goals += Ride.bGoal;
		}

		Controllers.Free();
		static float NextLog = 0.f;

		if (NextLog > Time + 10.f || Time >= NextLog && Landed < Jumped + Riding)
		{
			NextLog = Time + 5.f;
			auto Manager = ReadObject(GetWorld()->GetGameMode(), "ServerBotManager");
			auto Count = [&](const char* Name) { int Offset = Manager ? Manager->GetOffset(Name, false) : -1; return Offset != -1 ? Manager->Get<TArray<uint8>>(Offset).Num() : -1; };
			LOG_INFO(LogBots, "Game bots: bus: {} on it, {} jumped, {} landed, {} with a goal; drops from {:.0f} to {:.0f}, now {:.0f}; the manager knows {} places and {} buildings.", Riding, Jumped, Landed, Goals, DropStart, DropEnd, Time,
				Count("CachedValidPOIVolumeLocations"), Count("CachedBuildingFoundations"));
		}
	}

	// In the kill feed every bot was "Anonymous" (FISH, 28 December). Take that mode off, as on the newer builds, and give each bot a name.
	inline void NameBot(AController* Controller)
	{
		auto State = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());

		if (!State || !GameMode)
			return;

		static int Offset = State->GetOffset("bUsingAnonymousMode", false);
		static auto Mask = Offset != -1 ? GetFieldMask(State->GetProperty("bUsingAnonymousMode", false)) : (uint8_t)0;
		bool bAnonymous = Offset != -1 && State->ReadBitfieldValue(Offset, Mask);

		if (bAnonymous)
			State->SetBitfieldValue(Offset, Mask, false);

		int& Named = Match.Named[Controller];

		if (Named == Controller->InternalIndex + 1)
			return;

		Named = Controller->InternalIndex + 1;
		auto Before = State->GetPlayerName().ToString();
		GameMode->ChangeName(Controller, FishBots::NextBotName(), true);
		State->OnRep_PlayerName();

		// The game made them without a character ("Hero:None"), and waits for one before it calls their looks complete (28 December).
		if (auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn()))
		{
			FishBots::Bot Bot; // only for the shared helper
			Bot.PlayerState = State;
			Bot.Pawn = Pawn;
			static int HeroOffset = State->GetOffset("HeroType", false);
			auto Hero = HeroOffset != -1 ? State->Get<UObject*>(HeroOffset) : nullptr;

			if (!Hero)
				FishBots::ApplyRandomCosmetics(&Bot);

			if (Match.NameLogs < 5)
			{
				auto Now = HeroOffset != -1 ? State->Get<UObject*>(HeroOffset) : nullptr;
				LOG_INFO(LogBots, "Game bots: looks: {} before, {} now.", Hero ? Hero->GetName() : "none", Now ? Now->GetName() : "none");
			}
		}

		if (Match.NameLogs++ < 5)
		{
			LOG_INFO(LogBots, "Game bots: \"{}\" is now called \"{}\" (anonymous mode {}).", Before, State->GetPlayerName().ToString(), Offset == -1 ? "doesn't exist here" : bAnonymous ? "was on" : "was off");
		}
	}

	inline void TellAllBots()
	{
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);

			if (!Controller || Controller->IsActorBeingDestroyed())
				continue;

			if (!Nav11::IsGuard(Controller)) // Henchmen keep their own names.
				NameBot(Controller);

			TellBot(Controller);
		}

		Controllers.Free();
	}

	inline void DescribeStepFunctions()
	{
		for (auto Name : { L"FortServerBotManagerAthena.OnGamePhaseStepChanged", L"FortAthenaAIBotController.OnGamePhaseStepChanged", L"FortAthenaAIBotController.OnGamePhaseChanged", L"FortAthenaMutator_Bots.OnGamePhaseStepChanged" })
		{
			auto Function = FindObject<UFunction>((std::wstring(L"/Script/FortniteGame.") + Name).c_str());

			if (!Function)
				continue;

			LOG_INFO(LogBots, "Game bots: {} is at exe+0x{:x}.", Function->GetFullName(), __int64(Function->GetFunc()) - __int64(GetModuleHandleW(0)));
			OldBuilds::DumpFields((UClass*)Function, { "" });
		}
	}

	// The links between a bot, its decision parts (evaluators) and the bot manager. In the second test the trees ran, but every
	// evaluator gave up at once because its CachedServerManager was empty.
	inline void LinkParts(AController* Controller, const char* When)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto Manager = GameMode ? (UObject*)GameMode->GetServerBotManager() : nullptr;
		std::string Text = Manager ? "" : " the game mode has no bot manager;";

		Text += FillField(Controller, "CachedBotManager", Manager);
		Text += FillField(Controller, "CachedGameMode", GameMode);
		Text += FillField(Controller, "CachedBotMutator", Match.Mutator);

		int Offset = Controller->GetOffset("AIEvaluators", false), Digested = Controller->GetOffset("DigestedBotSkillSets", false), Parts = 0, Filled = 0;

		if (Offset != -1)
		{
			auto& Evaluators = Controller->Get<TArray<UObject*>>(Offset);
			Parts = Evaluators.Num();

			for (int i = 0; i < Parts; ++i)
			{
				auto Part = Evaluators.at(i);

				if (!Part || !Part->IsValidLowLevel())
					continue;

				auto Result = FillField(Part, "CachedServerManager", Manager) + FillField(Part, "CachedBotController", Controller) + FillSkillSets(Part, Controller);
				Filled += Result.find("filled") != std::string::npos;

				if (!Match.bDescribed)
					Text += " [" + Part->ClassPrivate->GetName() + Result + "]";
			}
		}

		bool bFirst = Parts > 0 && !Match.bDescribed;

		if (bFirst)
		{
			Match.bDescribed = true;

			if (auto Part = Controller->Get<TArray<UObject*>>(Offset).at(0); Part && Part->IsValidLowLevel())
				OldBuilds::DumpFields(Part->ClassPrivate, { "" });
		}

		if (++Match.Linked <= 6 || bFirst)
		{
			LOG_INFO(LogBots, "Game bots: {} {}: {} evaluators, {} linked by us, {} skill sets.{}", Controller->GetName(), When, Parts, Filled,
				Digested != -1 ? Controller->Get<TArray<UObject*>>(Digested).Num() : -1, Text);
		}
	}

	// From 12.00 on a controller refuses every tree until its bot manager says that it's ready (read in the exe: 12.61's 0x169ADA0 looks at
	// the byte 0x4D0 of CachedBotManager, 12.00's 0x1530C40 at 0x470, 13.40's 0x1BD0EB0 at 0x458). The game sets that once the navmesh has loaded, which it never does for us.
	inline void MarkManagerReady(AController* Controller)
	{
		static int ManagerOffset = Controller->GetOffset("CachedBotManager", false);
		int ReadyOffset = RvaOnBuild(12.61, 0x169ADA0) ? 0x4D0 : RvaOnBuild(12.00, 0x1530C40) ? 0x470 : RvaOnBuild(13.40, 0x1BD0EB0) ? 0x458 : -1;

		if (ReadyOffset == -1 || ManagerOffset == -1)
			return;

		static auto ManagerClass = FindObject<UClass>(L"/Script/FortniteGame.FortServerBotManagerAthena");
		auto Manager = Controller->Get<UObject*>(ManagerOffset);

		if (!Manager)
			return; // Then nothing is checked.

		bool bIsManager = ManagerClass && Manager->IsValidLowLevel() && Manager->IsA(ManagerClass);
		static FLogBudget Budget{ 3 };

		if (Budget.Take())
			LOG_INFO(LogBots, "Game bots: {} asks {} whether it's ready: {}.", Controller->GetName(), bIsManager ? Manager->GetName() : "something else", bIsManager ? (int)Manager->Get<uint8>(ReadyOffset) : -1);

		if (bIsManager && !Manager->Get<uint8>(ReadyOffset))
			Manager->Get<uint8>(ReadyOffset) = 1;
	}

	// The mutator gives a bot its behaviour tree, but nothing started it: in the first test all 95 stood still until the storm took them.
	inline void StartTree(AController* Controller)
	{
		static FishBots::FnCall Run("/Script/AIModule.AIController.RunBehaviorTree");
		auto Tree = ReadObject(Controller, "BehaviorTree");

		// Once the first bot has told the manager that it's ready (below), the game starts the trees of all later ones by itself. They need
		// an inventory all the same: in the first test match on 12.61 only 1 of 95 had one, and nobody else could loot or fight.
		GiveInventory(Controller);

		if (ReadObject(Controller, "BrainComponent"))
		{
			static FLogBudget Budget{ 3 };

			if (Budget.Take())
				LOG_INFO(LogBots, "Game bots: the game started the tree of {} itself.", Controller->GetName());

			LinkParts(Controller, "with a tree from the game");
			return;
		}

		if (!Run.IsValid() || !Tree)
			return;

		// The tree reads these every frame. On 26.30 the server crashed when they were missing.
		std::string Missing;

		for (auto Name : { "CachePerceptionDigestedSkillSet", "CacheAimingDigestedSkillSet", "CacheMovementSkillSet" })
		{
			if (!ReadObject(Controller, Name))
				Missing += std::string(" ") + Name;
		}

		if (!Missing.empty())
		{
			if (Match.Started < 3)
				LOG_WARN(LogBots, "Game bots: {} isn't started, it has no{}.", Controller->GetName(), Missing);

			++Match.Started;
			return;
		}

		if (Match.Started < 3)
			LOG_INFO(LogBots, "Game bots: starting {} for {} (its blackboard {}, first node {}; the bot's blackboard {}).", Tree->GetPathName(), Controller->GetName(), NameAt(Tree, "BlackboardAsset"), NameAt(Tree, "RootNode"), NameAt(Controller, "Blackboard"));

		MarkManagerReady(Controller);
		LinkParts(Controller, "before its tree");
		Run.Reset().Set<UObject*>("BTAsset", Tree).Call(Controller);
		LinkParts(Controller, "after its tree");
		TellBot(Controller);

		if (!ReadObject(Controller, "BrainComponent"))
			Nav11::State.WithoutTree[Controller] = Controller->InternalIndex; // Then only our own code moves it.

		if (++Match.Started <= 3)
			LOG_INFO(LogBots, "Game bots: the tree {}, brain {}.", Run.Get<bool>("ReturnValue", false) ? "runs" : "was refused", ReadObject(Controller, "BrainComponent") ? "made" : "none");
	}

	inline void StartWaiting(float Time)
	{
		for (size_t i = 0; i < Match.Waiting.size();)
		{
			auto Bot = Match.Waiting[i];

			if (Time < Bot.StartTime)
			{
				++i;
				continue;
			}

			Match.Waiting.erase(Match.Waiting.begin() + i);

			if (FishBots::IsLive(Bot.Controller, Bot.Index))
				StartTree(Bot.Controller);
		}
	}

	// One bot from the game's mutator, at a warmup start.
	inline void AskForBot()
	{
		static FishBots::FnCall SpawnBot("/Script/FortniteGame.FortAthenaMutator_Bots.SpawnBot");
		static auto StartClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerStartWarmup");
		auto PawnClass = GetPawnClass();
		++Match.Asked;

		if (!SpawnBot.IsValid() || !PawnClass || !StartClass || !Match.Mutator)
		{
			GiveUp(std::format("can't ask the mutator for bots (function {}, pawn class {}, mutator {})", SpawnBot.IsValid(), PawnClass != nullptr, Match.Mutator != nullptr));
			return;
		}

		auto Starts = UGameplayStatics::GetAllActorsOfClass(GetWorld(), StartClass);
		AActor* Start = Starts.Num() > 0 ? Starts.at((int)FishBots::RandomRange(0.f, Starts.Num() - 0.01f)) : nullptr;
		Starts.Free();

		if (!Start)
			return;

		SpawnBot.Reset().Set<UObject*>("BotPawnClass", PawnClass).Set<UObject*>("InSpawnLocator", Start).Set("InSpawnLocation", Start->GetActorLocation())
			.Set("InSpawnRotation", FRotator{}).Set("bSnapToGround", true).Call(Match.Mutator);

		auto Pawn = SpawnBot.Get<AFortPlayerPawnAthena*>("ReturnValue", nullptr);
		auto Controller = Pawn ? (AController*)Pawn->GetController() : nullptr;
		Match.Made += Pawn != nullptr;

		if (Controller)
			Match.Waiting.push_back({ Controller, Controller->InternalIndex, FishBots::Now() + 1.f });

		if (Match.Made == 1)
			Match.NextAsk = FishBots::Now() + 5.f; // See how the first one does before the others.

		if (Match.Asked <= 3 || (!Pawn && Match.Asked <= 10))
		{
			LOG_INFO(LogBots, "Game bots: asked for bot {}: pawn {}, controller {}, player state {}.", Match.Asked, Pawn ? Pawn->GetName() : "none",
				Controller ? Controller->ClassPrivate->GetName() : "none", Controller && Controller->GetPlayerState() ? Controller->GetPlayerState()->ClassPrivate->GetName() : "none");
		}

		if (Match.Asked == 10 && Match.Made == 0)
			GiveUp("the game's mutator made none of 10 bots");
	}

	inline void Log(EAthenaGamePhase Phase)
	{
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		static int BotsLeftOffset = GameState->GetOffset("PlayerBotsLeft", false);
		static int AliveBotsOffset = GameMode->GetOffset("AliveBots", false);
		int WithPawn = 0, WithState = 0, Moving = 0, Armed = 0, Shown = 0;
		std::string Details;
		std::map<AActor*, FVector> Places;

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);

			if (!Controller || Controller->IsActorBeingDestroyed() || Nav11::IsGuard(Controller))
				continue;

			auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());
			WithState += Controller->GetPlayerState() != nullptr;

			if (!Pawn || Pawn->IsActorBeingDestroyed())
				continue;

			++WithPawn;

			if (ReadObject(Controller, "BrainComponent"))
				LinkParts(Controller, "later"); // Evaluators can also be made while the tree runs.

			auto Place = Pawn->GetActorLocation();
			auto Last = Match.LastPlaces.find(Controller);
			double Moved = Last != Match.LastPlaces.end() ? FishBots::Dist3D(Last->second, Place) : 0;
			Places[Controller] = Place;
			Moving += Moved > 100;
			auto Weapon = Pawn->GetCurrentWeapon();
			Armed += Weapon != nullptr;

			if (Shown < 3)
			{
				if (++Shown == 1)
					LogBlackboard(Controller);

				Details += std::format(" [{} at {:.0f} {:.0f} {:.0f}, moved {:.0f}, health {:.0f}, weapon {}, brain {}, tree {}]", Controller->GetName(), (double)Place.X, (double)Place.Y, (double)Place.Z,
					Moved, Pawn->GetHealth(), Weapon ? Weapon->ClassPrivate->GetName() : "none", NameAt(Controller, "BrainComponent"), NameAt(Controller, "BehaviorTree"));
			}
		}

		int Total = Controllers.Num();
		Controllers.Free();
		Match.LastPlaces = Places;
		Match.MostBots = (std::max)(Match.MostBots, WithPawn);

		LOG_INFO(LogBots, "Game bots: phase {}, {} controllers, {} with a player state, {} with a body, {} moving, {} holding something; game counts {} alive bots, {} bots left, {} players left.{}",
			(int)Phase, Total, WithState, WithPawn, Moving, Armed, AliveBotsOffset != -1 ? GameMode->Get<TArray<UObject*>>(AliveBotsOffset).Num() : -1,
			BotsLeftOffset != -1 ? GameState->Get<int>(BotsLeftOffset) : -1, GameState->GetPlayersLeft(), Details);
	}

	// The server only sends what is near the place a player looks from. After the bus, no loot and no bots near FISH arrived for three
	// minutes (28 December). If the view is still on the bus, or anything but the player's own body, put it on the body. Logs both.
	inline void WatchViews(float Time)
	{
		static FishBots::FnCall SetView("/Script/Engine.PlayerController.SetViewTargetWithBlend");
		auto NetDriver = GetWorld()->GetNetDriver();
		bool bLog = Time >= Match.NextViewLog;

		if (!NetDriver)
			return;

		if (bLog)
			Match.NextViewLog = Time + 10.f;

		auto& Connections = NetDriver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Connection = Connections.at(i);
			auto Player = Connection ? Cast<AFortPlayerControllerAthena>(Connection->GetPlayerController()) : nullptr;
			auto Pawn = Player ? Cast<AFortPlayerPawnAthena>(Player->GetPawn()) : nullptr;
			auto State = Player ? Cast<AFortPlayerStateAthena>(Player->GetPlayerState()) : nullptr;

			if (!Pawn || !State || Pawn->IsActorBeingDestroyed() || Pawn->GetHealth() <= 0.f || State->IsInAircraft())
				continue;

			static int ConnectionViewOffset = Connection->GetOffset("ViewTarget", false);
			auto View = Player->GetViewTarget();
			auto Sent = ConnectionViewOffset != -1 ? Connection->Get<AActor*>(ConnectionViewOffset) : nullptr;
			bool bWrong = View != Pawn;

			if (bLog || bWrong && Match.ViewLogs++ < 10)
			{
				auto At = Pawn->GetActorLocation(), ViewAt = View ? View->GetActorLocation() : FVector(), SentAt = Sent ? Sent->GetActorLocation() : FVector();
				LOG_INFO(LogNet, "View: {} is at {:.0f} {:.0f}, looks from {} at {:.0f} {:.0f}, things are sent for {} at {:.0f} {:.0f}{}.", Pawn->GetName(), (double)At.X, (double)At.Y, View ? View->GetName() : "nothing", (double)ViewAt.X, (double)ViewAt.Y,
					Sent ? Sent->GetName() : "nothing", (double)SentAt.X, (double)SentAt.Y, bWrong ? "; put on the body" : "");
			}

			if (bWrong && SetView.IsValid())
				SetView.Reset().Set<AActor*>("NewViewTarget", Pawn).Call(Player);
		}
	}

	// The line in the kill feed comes from the dead one's player state. For players our own death hook fills that in, and a bot never
	// gets there (FISH, 23:10 on 27 December). The same goes for the kill of whoever did it (FISH, 28 December).
	// Called for each hit the server sends. The game leaves LastHitBy empty here (01:50 on 28 December). If the message names no victim,
	// it's the bot closest to the place that was hit.
	inline void OnHit(AFortPawn* Shooter, AFortPawn* Victim, const FVector* Place)
	{
		bool bNamed = Victim != nullptr;

		if (!bNamed && Place)
		{
			double Nearest = 250;

			for (auto& [Controller, Known] : Match.Alive)
			{
				if (!FishBots::IsLive(Known.Pawn, Known.PawnIndex) || (AActor*)Known.Pawn == (AActor*)Shooter)
					continue;

				double Distance = FishBots::Dist3D(Known.Pawn->GetActorLocation(), *Place);

				if (Distance < Nearest)
				{
					Nearest = Distance;
					Victim = Known.Pawn;
				}
			}
		}

		if (!Shooter || !Victim || Shooter == Victim)
			return;

		Fight11::OnHit(Shooter, Victim);
		auto Held = Shooter->GetCurrentWeapon();
		auto Weapon = Held ? (UObject*)Held->GetWeaponData() : nullptr;
		Match.Hits[Victim] = { Shooter, Weapon, Victim->InternalIndex, Shooter->InternalIndex, Weapon ? Weapon->InternalIndex : -1, FishBots::Now() };

		if (Match.HitLogs++ < 20)
			LOG_INFO(LogBots, "Game bots: {} hit {} ({}) with {}.", Shooter->GetName(), Victim->GetName(), bNamed ? "named" : "by the place", Weapon ? Weapon->GetName() : "nothing");
	}

	inline void ReportDeaths()
	{
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);

			if (!Controller || Controller->IsActorBeingDestroyed())
				continue;

			auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());
			auto State = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());

			if (Pawn && State && !Nav11::IsGuard(Controller) && !Pawn->IsActorBeingDestroyed() && Pawn->GetHealth() > 0.f)
				Match.Alive[Controller] = { Controller->InternalIndex, Pawn->InternalIndex, State->InternalIndex, Pawn, State, Pawn->GetActorLocation() };
		}

		Controllers.Free();

		for (auto It = Match.Alive.begin(); It != Match.Alive.end();)
		{
			auto Known = It->second;
			bool bPawn = FishBots::IsLive(Known.Pawn, Known.PawnIndex) && !Known.Pawn->IsActorBeingDestroyed(), bState = FishBots::IsLive(Known.State, Known.StateIndex) && !Known.State->IsActorBeingDestroyed();

			if (bPawn && Known.Pawn->GetHealth() > 0.f)
			{
				++It;
				continue;
			}

			auto DeadController = (AController*)It->first; // Only compared.
			It = Match.Alive.erase(It);
			auto By = bPawn ? (AController*)FishBots::Native::GetLastHitBy(Known.Pawn) : nullptr;
			bool bBy = By && By->IsValidLowLevel() && By->GetOffset("PlayerState", false) != -1;
			auto KillerState = bBy ? Cast<AFortPlayerStateAthena>(By->GetPlayerState()) : nullptr;
			auto KillerPawn = bBy ? Cast<AFortPawn>(By->GetPawn()) : nullptr;
			int Score = MemberOffsets::FortPlayerStateAthena::KillScore;
			auto Found = Match.Hits.find(Known.Pawn);
			auto Hit = Found != Match.Hits.end() && Found->second.PawnIndex == Known.PawnIndex ? Found->second : FHit{};

			// In the storm, a hit from a while ago wasn't what did it.
			if (!KillerState && FishBots::IsLive(Hit.Shooter, Hit.ShooterIndex) && FishBots::Now() - Hit.Time < (FishBots::IsInStorm(Known.Place) ? 1.5f : 30.f))
			{
				KillerPawn = Hit.Shooter;
				KillerState = Cast<AFortPlayerStateAthena>(KillerPawn->GetPlayerState());
			}

			if (Match.DeathLogs++ < 100)
			{
				LOG_INFO(LogBots, "Game bots: {} died at {:.0f} {:.0f} (body {}, player state {}), hit last by {}, who has {} eliminations.", bState ? Known.State->GetPlayerName().ToString() : "a bot", (double)Known.Place.X, (double)Known.Place.Y,
					bPawn ? "there" : "gone", bState ? "there" : "gone", KillerState ? KillerState->GetPlayerName().ToString() : "nobody", KillerState && Score > 0 ? KillerState->Get<int>(Score) : -1);
			}

			if (!bState || !bPawn) // All bodies that vanish at once are a match that ends, not deaths.
				continue;

			Fight11::DropGear(DeadController, Known.Place);

			if (KillerState && KillerState != Known.State)
			{
				int TeamScore = MemberOffsets::FortPlayerStateAthena::TeamKillScore;

				if (Score > 0)
					++KillerState->Get<int>(Score);

				if (TeamScore > 0)
					++KillerState->Get<int>(TeamScore);

				KillerState->ClientReportKill(Known.State);
			}

			FishBots::Bot Dead;
			Dead.Pawn = Known.Pawn;
			Dead.PawnIndex = Known.PawnIndex;
			Dead.PlayerState = Known.State;
			Dead.LastKnownLocation = Known.Place;

			if (KillerState && KillerPawn && KillerPawn == Hit.Shooter)
			{
				FishBots::CreditHit(&Dead, KillerPawn, FishBots::IsLive(Hit.Weapon, Hit.WeaponIndex) ? Hit.Weapon : nullptr);
				Dead.LastHitTime = Hit.Time;
			}

			FishBots::ReportDeath(&Dead, KillerState, KillerPawn);
		}
	}

	// The first test matches on 12.61: the game went to its last phase a few minutes after the bus, with all 95 bots alive. It only
	// moves the storm in the phase before that, so the circle stopped at 800 m and the match never ended. Go back while a fight is left.
	inline void KeepStormGoing(AFortGameStateAthena* GameState)
	{
		auto Phase = GameState->GetGamePhase();

		if (Phase == EAthenaGamePhase::SafeZones)
			Match.StormStep = GameState->GetGamePhaseStep();

		if (Phase != EAthenaGamePhase::EndGame || !Match.StormStep)
			return;

		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaAIBotController::StaticClass());
		int Bots = 0, Players = CountPlayers();

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AController*)Controllers.at(i);
			auto Pawn = Controller && !Controller->IsActorBeingDestroyed() ? Cast<AFortPlayerPawnAthena>(Controller->GetPawn()) : nullptr;
			Bots += Pawn && !Nav11::IsGuard(Controller) && !Pawn->IsActorBeingDestroyed() && Pawn->GetHealth() > 0.f;
		}

		Controllers.Free();

		if (Bots < 2 && (Bots < 1 || Players < 1)) // One team left (players may be on the same one): the match really is over.
			return;

		if (Match.EarlyEnds++ < 5 || Match.EarlyEnds % 1000 == 0)
		{
			auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
			static int BotsLeftOffset = GameState->GetOffset("PlayerBotsLeft", false);
			static int AliveBotsOffset = GameMode->GetOffset("AliveBots", false);
			static int CircleOffset = GameMode->GetOffset("SafeZonePhase", false);

			LOG_WARN(LogBots, "Game bots: the game ended the match (step {}) with {} bots and {} players alive, back to the storm (number {}). Its counts: {} teams, {} players, {} bots left, {} alive bots. Circle {}, storm {}.",
				(int)GameState->GetGamePhaseStep(), Bots, Players, Match.EarlyEnds, GameState->GetTeamsLeft(), GameState->GetPlayersLeft(),
				BotsLeftOffset != -1 ? GameState->Get<int>(BotsLeftOffset) : -1, AliveBotsOffset != -1 ? GameMode->Get<TArray<UObject*>>(AliveBotsOffset).Num() : -1,
				CircleOffset != -1 ? GameMode->Get<int>(CircleOffset) : -1, GameState->IsSafeZonePaused() ? "paused" : "running");
		}

		GameState->GetGamePhase() = EAthenaGamePhase::SafeZones;
		GameState->GetGamePhaseStep() = *Match.StormStep;
	}

	inline void TickUnguarded()
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !Cast<AFortGameModeAthena>(GetWorld()->GetGameMode()))
			return;

		float Time = FishBots::Now();

		if (Match.World != GetWorld() || Time < Match.LastTick) // Another map, or the same one started again.
		{
			Match = FMatch{};
			BotMutator = nullptr;
			Nav11::State = Nav11::FState{};
			Walk11::State = Walk11::FState{};
			Fight11::State = Fight11::FState{};
			Match.World = GetWorld();
		}

		Match.LastTick = Time;
		KeepStormGoing(GameState);
		auto Phase = GameState->GetGamePhase();

		if (Time >= Match.NextLook)
		{
			Match.NextLook = Time + 1.f;
			ForceRating();
			LookForMutator();
		}

		Nav11::Tick();
		auto IsOnBus = [](AActor* Controller) { auto Ride = Match.Rides.find(Controller); return Ride != Match.Rides.end() && Ride->second.bIn; };
		Walk11::Tick(Time, Phase > EAthenaGamePhase::Warmup, IsOnBus);
		Fight11::Tick(Time, Phase > EAthenaGamePhase::Warmup, IsOnBus);

		if (Match.FirstPlayerTime < 0.f)
		{
			if (Phase != EAthenaGamePhase::Warmup || CountPlayers() == 0 && !TestMode::IsOn())
				return;

			Match.FirstPlayerTime = Time;
			FishBots::SetWarmupCountdownEnd(Time + GetWarmupSeconds());
			LOG_INFO(LogBots, "Game bots: first player is in, the bus starts in {:.0f}s.", GetWarmupSeconds());
		}

		if (Time >= Match.NextLog)
		{
			Match.NextLog = Time + 5.f;
			Log(Phase);
		}

		StartWaiting(Time);

		if (Time >= Match.NextLink && !Match.LastPlaces.empty())
		{
			Match.NextLink = Time + 2.f;
			LinkAllParts();
			TellAllBots();
		}

		if (Phase >= EAthenaGamePhase::Aircraft && Time >= Match.NextRide)
		{
			Match.NextRide = Time + 0.1f;
			TickBus(Time, Phase);
		}

		if (Phase > EAthenaGamePhase::Warmup && Time >= Match.NextDeathLook)
		{
			Match.NextDeathLook = Time + 0.1f;
			ReportDeaths();
		}

		if (Phase > EAthenaGamePhase::Warmup && Time >= Match.NextViewLook)
		{
			Match.NextViewLook = Time + 1.f;
			WatchViews(Time);
		}

		if (Phase != EAthenaGamePhase::Warmup)
			return;

		float Waited = Time - Match.FirstPlayerTime;

		int Wanted = (std::min)(FishBots::TargetPlayerCount - CountPlayers(), FishBots::MaxBots);

		// Turning the game's bots off and on again makes it spawn the missing ones, here with a fixed number instead of a rating.
		if (Match.QuickSpawnStep == 0 && Waited >= QuickSpawnAfterSeconds && Match.MostBots == 0 && Wanted > 0)
		{
			Match.QuickSpawnStep = 1;
			LOG_WARN(LogBots, "Game bots: the game spawned none by itself after {:.0f}s, trying its quick spawn for {} bots.", Waited, Wanted);
			RunCommand(std::format(L"Phoebe.QuickSpawnBypassMMR {}", Wanted));

			if (auto Amount = (int*)RvaOnBuild(11.50, 0x6C00774))
			{
				LOG_INFO(LogBots, "Game bots: the quick spawn number was {}.", *Amount);
				*Amount = Wanted;
			}

			RunCommand(L"Phoebe.Enable 0");
		}
		else if (Match.QuickSpawnStep == 1 && Waited >= QuickSpawnAfterSeconds + 1.f)
		{
			Match.QuickSpawnStep = 2;
			RunCommand(L"Phoebe.Enable 1");
		}

		if (!Match.bAsking && Waited >= AskAfterSeconds && Match.MostBots == 0)
		{
			Match.bAsking = true;
			LOG_WARN(LogBots, "Game bots: still none after {:.0f}s, asking its mutator for them.", Waited);
		}

		if (Match.bAsking && Match.Made < Wanted && Match.Asked < Wanted + 20 && Time >= Match.NextAsk)
		{
			Match.NextAsk = Time + 1.f / AsksPerSecond;
			AskForBot();
		}

		if (!bGaveUp && !Match.bBusAsked && Waited >= GetWarmupSeconds())
		{
			Match.bBusAsked = true;
			FishBots::bStartMatchRequested = true;
		}
	}

	inline void Tick()
	{
		if (!IsActive() || !FishBots::bEnabled || !FishBots::bFillLobby || !Globals::bStartedListening)
			return;

		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
			GiveUp(std::format("caught a crash at exe+0x{:x}", __int64(Address) - __int64(GetModuleHandleW(0))));
	}
}
