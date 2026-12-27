#pragma once

// 11.50 (prototype): lets the game fill the match with its own bots instead of FishBots.
//
// The playlist brings its own bot mutator (BP_Phoebe_Mutator). In the first match it was alive but spawned nobody: it picks how
// many bots of which skill to spawn from the lobby's average matchmaking rating, and without Epic's matchmaking that is -99999
// ("MMR bracket is not valid"). We also spawned a second mutator, which the game refuses ("Bot Mutator already present!").
//
// So: no second mutator, and the game's own test switch gives it a rating. If the game still hasn't spawned a bot a while after the
// first player joined, we ask its mutator for them one by one (FortAthenaMutator_Bots.SpawnBot). If that fails too, FishBots runs.
// What the bots do is logged ("Game bots:"), to learn from for the later builds.

#include "fishbots.h"
#include "FortServerBotManagerAthena.h"
#include "oldbuilds.h"
#include <cmath>
#include <format>
#include <map>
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

	inline bool IsActive() { return bEnabled && !bGaveUp && std::abs(Fortnite_Version - 11.50) < 0.001; }

	struct FNewBot
	{
		AController* Controller = nullptr;
		int Index = -1;
		float StartTime = 0.f;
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
		int LastStep = -1;
		std::vector<FNewBot> Waiting; // Made, but their behaviour tree hasn't been started yet.
		std::map<AActor*, FVector> LastPlaces;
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
				auto Object = (UObject*)Field;

				if (Object->ClassPrivate && Object->ClassPrivate->GetName() == "ObjectProperty" && !SkillStem(Object->GetName()).empty())
					Fields.push_back({ Object->GetName(), *(int*)(__int64(Field) + Offsets::Offset_Internal) });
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

	// The game makes its bot manager itself and tells it about each step of the match. Ours is made by hand, so nobody tells it.
	// The step is passed on here. What the function wants isn't known, so it is only called if all it takes is the step.
	inline void PassStepOn()
	{
		static auto Function = FindObject<UFunction>(L"/Script/FortniteGame.FortServerBotManagerAthena.OnGamePhaseStepChanged");
		static bool bStopped = false;
		static int StepAt = -1;
		static bool bRead = false;

		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());

		if (!Function || !GameMode || !OurManager || (UObject*)GameMode->GetServerBotManager() != OurManager || bStopped)
			return;

		if (!bRead)
		{
			bRead = true;
			std::string Text;
			int Steps = 0;

			for (auto Field = *(void**)(__int64(Function) + Offsets::Children); Field; Field = GetNext(Field))
			{
				auto Object = (UObject*)Field;
				auto Kind = Object->ClassPrivate ? Object->ClassPrivate->GetName() : "?";
				int Offset = *(int*)(__int64(Field) + Offsets::Offset_Internal);
				Text += std::format(" {} ({} 0x{:x})", Object->GetName(), Kind, Offset);

				if (Kind == "ByteProperty" || Kind == "EnumProperty")
				{
					++Steps;
					StepAt = Offset;
				}
				else
				{
					bStopped = true;
				}
			}

			bStopped |= Steps != 1 || StepAt < 0 || StepAt > 0x38;
			LOG_INFO(LogBots, "Game bots: the manager's step function is at exe+0x{:x}, takes{}, {}.", __int64(Function->GetFunc()) - __int64(GetModuleHandleW(0)),
				Text.empty() ? " nothing" : Text, bStopped ? "not called" : "called at each step");

			if (bStopped)
				return;
		}

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		int Step = GameState ? (int)GameState->GetGamePhaseStep() : -1;

		if (Step == -1 || Step == Match.LastStep)
			return;

		Match.LastStep = Step;

		struct FCall { UObject* Manager; UFunction* Function; uint8 Params[0x40]; };
		FCall Call{ GameMode->GetServerBotManager(), Function, {} };
		Call.Params[StepAt] = (uint8)Step;

		LOG_INFO(LogBots, "Game bots: telling the manager about step {}.", Step);
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void* Context) { auto Ask = (FCall*)Context; Ask->Manager->ProcessEvent(Ask->Function, Ask->Params); }, &Call, &Address))
		{
			bStopped = true;
			LOG_WARN(LogBots, "Game bots: the manager crashed on step {} at exe+0x{:x}; it isn't told about steps anymore.", Step, __int64(Address) - __int64(GetModuleHandleW(0)));
		}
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

	// The mutator gives a bot its behaviour tree, but nothing started it: in the first test all 95 stood still until the storm took them.
	inline void StartTree(AController* Controller)
	{
		static FishBots::FnCall Run("/Script/AIModule.AIController.RunBehaviorTree");
		auto Tree = ReadObject(Controller, "BehaviorTree");

		if (!Run.IsValid() || !Tree || ReadObject(Controller, "BrainComponent"))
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
			LOG_INFO(LogBots, "Game bots: starting {} for {}.", Tree->GetName(), Controller->GetName());

		LinkParts(Controller, "before its tree");
		Run.Reset().Set<UObject*>("BTAsset", Tree).Call(Controller);
		LinkParts(Controller, "after its tree");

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

	inline std::string NameAt(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		auto Value = Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
		return Offset == -1 ? "no such field" : Value ? Value->GetName() : "none";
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

			if (!Controller || Controller->IsActorBeingDestroyed())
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
				++Shown;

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

	inline void TickUnguarded()
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !Cast<AFortGameModeAthena>(GetWorld()->GetGameMode()))
			return;

		float Time = FishBots::Now();

		if (Match.World != GetWorld() || Time < Match.LastTick) // Another map, or the same one started again.
		{
			Match = FMatch{};
			Match.World = GetWorld();
		}

		Match.LastTick = Time;
		auto Phase = GameState->GetGamePhase();

		if (Time >= Match.NextLook)
		{
			Match.NextLook = Time + 1.f;
			ForceRating();
			LookForMutator();
		}

		if (Match.FirstPlayerTime < 0.f)
		{
			if (Phase != EAthenaGamePhase::Warmup || CountPlayers() == 0)
				return;

			Match.FirstPlayerTime = Time;
			FishBots::SetWarmupCountdownEnd(Time + WarmupSeconds);
			LOG_INFO(LogBots, "Game bots: first player is in, the bus starts in {:.0f}s.", WarmupSeconds);
		}

		if (Time >= Match.NextLog)
		{
			Match.NextLog = Time + 5.f;
			Log(Phase);
		}

		StartWaiting(Time);
		PassStepOn();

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

		if (!bGaveUp && !Match.bBusAsked && Waited >= WarmupSeconds)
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
