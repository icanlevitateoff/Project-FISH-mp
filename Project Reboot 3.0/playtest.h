#pragma once

// -fishplaytest on a player's game: joins the server on this PC, plays the first minutes of a match by script and writes down what
// worked. It goes with a server without -fishtest. Results go to %TEMP%\FishMP\play-<version>.json, in the same form as the server's
// own test (botmatch.h): "wait" is a check it never reached. At the end the game closes itself.
//
// It sees what the player's game knows, not what is on the screen.

#include "selftest.h"
#include "build_info.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace PlayTest
{
	using SelfTest::Loc3;
	using SelfTest::Params;

	enum EState { Wait, Pass, Fail, Skip };

	struct FStep
	{
		const char* Name;
		float Seconds; // until it counts as failed
		std::function<void()> Start;
		std::function<int()> Look; // Wait while it isn't decided
		int State = Wait;
		std::string Detail;
	};

	inline std::vector<FStep> Steps;
	inline size_t Index = 0;
	inline ULONGLONG BeganAt = 0, StepAt = 0, PauseUntil = 0, NextWrite = 0;
	inline bool bFinished = false;

	// What a step remembers.
	inline Loc3 From;
	inline double WalkX = 0, WalkY = 0, Highest = 0;
	inline ULONGLONG WalkUntil = 0, NextTry = 0;
	inline int Tries = 0;
	inline bool bLet = false;
	inline std::set<std::string> ActiveBefore;
	inline UObject* Container = nullptr;

	inline bool IsOn()
	{
		static const bool bOn = std::string(GetCommandLineA()).find("-fishplaytest") != std::string::npos;
		return bOn;
	}

	inline float Since(ULONGLONG When) { return (GetTickCount64() - When) / 1000.f; }
	inline double Distance(const Loc3& A, const Loc3& B) { return std::hypot(A.X - B.X, A.Y - B.Y); }
	inline void Say(const std::string& Text) { Steps[Index].Detail = Text; }

	inline void Write()
	{
		static const char* Names[] = { "wait", "pass", "fail", "skip" };
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		auto Path = Folder + L"\\play-" + std::format(L"{:.2f}", Fortnite_Version) + L".json", Part = Path + L".part";
		auto Text = std::format("{{\"format\":1,\"version\":\"{:.2f}\",\"commit\":\"{}\",\"finished\":{},\"seconds\":{},\"now\":\"{}\",\"checks\":[", Fortnite_Version, FISHMP_COMMIT, bFinished ? "true" : "false",
			(int)Since(BeganAt), Index < Steps.size() ? std::format("player: {}, {} s", Steps[Index].Name, (int)Since(StepAt)) : std::string("done"));

		for (size_t i = 0; i < Steps.size(); ++i)
		{
			std::string Detail;

			for (char C : Steps[i].Detail) // Names of objects can be in here.
				Detail += C == '"' || C == '\\' || (unsigned char)C < 32 ? ' ' : C;

			Text += std::format("{}{{\"name\":\"{}\",\"state\":\"{}\",\"detail\":\"{}\"}}", i ? "," : "", Steps[i].Name, Names[Steps[i].State], Detail);
		}

		{
			std::ofstream File(Part.c_str(), std::ios::trunc | std::ios::binary);
			File << Text << "]}\n";
		}
		MoveFileExW(Part.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING);
	}

	// The match's phase as this game knows it. On newer versions it's on a part of the game state.
	inline int GetPhase()
	{
		static auto PartClass = FindObject<UClass>(L"/Script/FortniteGame.FortGameStateComponent_BattleRoyaleGamePhaseLogic");
		auto GameState = SelfTest::GetObjectProp((UObject*)GetWorld(), "GameState");
		auto Holder = GameState && PartClass ? (UObject*)((AActor*)GameState)->GetComponentByClass(PartClass) : nullptr;

		if (!Holder)
			Holder = GameState;

		int Offset = Holder ? Holder->GetOffset("GamePhase", false) : -1;
		return Offset == -1 ? -1 : (int)Holder->Get<uint8>(Offset);
	}

	inline std::set<std::string> GetActive()
	{
		static int CountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		std::set<std::string> Names;

		for (auto& Ability : SelfTest::GetAbilities())
		{
			if (CountOffset != -1 && *((uint8*)Ability.Spec + CountOffset) > 0)
				Names.insert(Ability.Name);
		}

		return Names;
	}

	// An ability that wasn't active when the step began.
	inline std::string FindNewActive()
	{
		for (auto& Name : GetActive())
		{
			if (!ActiveBefore.contains(Name))
				return Name;
		}

		return "";
	}

	inline FStep WalkStep(const char* Name)
	{
		return { Name, 12.f, []
		{
			From = SelfTest::GetLocation(SelfTest::GetLocalPawn());
			Tries = 0;
			NextTry = 0;
			WalkUntil = 0;
		}, []
		{
			auto Place = SelfTest::GetLocation(SelfTest::GetLocalPawn());
			double Way = Distance(From, Place);
			Say(std::format("{:.0f} units from where it began, {} directions tried", Way, Tries));

			// A second after it stopped the server has had its say.
			if (Way > 250 && WalkUntil && GetTickCount64() > WalkUntil + 1000)
				return (int)Pass;

			if (GetTickCount64() >= NextTry && Tries < 4 && Way < 250)
			{
				constexpr double Directions[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
				WalkX = Directions[Tries][0];
				WalkY = Directions[Tries][1];
				WalkUntil = GetTickCount64() + 1500;
				NextTry = WalkUntil + 1200;
				++Tries;
			}

			return (int)Wait;
		} };
	}

	inline FStep JumpStep(const char* Name)
	{
		return { Name, 2.f, []
		{
			auto Pawn = SelfTest::GetLocalPawn();
			From = SelfTest::GetLocation(Pawn);
			Highest = 0;
			bLet = false;
			Params("/Script/Engine.Character.Jump").Call(Pawn);
		}, []
		{
			auto Pawn = SelfTest::GetLocalPawn();
			Highest = (std::max)(Highest, SelfTest::GetLocation(Pawn).Z - From.Z);
			Say(std::format("rose {:.0f} units", Highest));

			if (!bLet && Since(StepAt) > 0.3f)
			{
				bLet = true;
				Params("/Script/Engine.Character.StopJumping").Call(Pawn);
			}

			return (int)(Highest > 40 && Since(StepAt) > 1.5f ? Pass : Wait);
		} };
	}

	inline int GetContainerState(UObject* Object) // 1 searched, 0 not, -1 unknown
	{
		int Offset = SelfTest::IsLive(Object) ? Object->GetOffset("bAlreadySearched", false) : -1;
		return Offset == -1 ? -1 : Object->ReadBitfieldValue(Offset, GetFieldMask(Object->GetProperty("bAlreadySearched", false)));
	}

	inline void BuildSteps()
	{
		Steps.push_back({ "joined", 300.f, [] { NextTry = GetTickCount64() + 20000; Tries = 0; }, []
		{
			auto World = (UObject*)GetWorld();
			auto Map = SelfTest::IsLive(World) ? World->GetName() : std::string("none");
			bool bMenu = Map.find("Frontend") != std::string::npos;
			Say(std::format("map {}, asked to join {} times", Map, Tries));

			if (!bMenu && Tries > 0 && SelfTest::GetLocalPawn())
				return (int)Pass;

			if (bMenu && GetTickCount64() >= NextTry && Tries < 3)
			{
				++Tries;
				NextTry = GetTickCount64() + 90000;
				LOG_INFO(LogInit, "[PlayTest] joining the server on this PC.");
				SelfTest::Command(L"open 127.0.0.1");
			}

			return (int)Wait;
		} });

		Steps.push_back({ "inventory", 20.f, nullptr, []
		{
			static int EntriesOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ReplicatedEntries", false);
			auto Inventory = SelfTest::GetObjectProp(SelfTest::GetLocalPC(), "WorldInventory");
			int Offset = Inventory ? Inventory->GetOffset("Inventory", false) : -1;
			int Count = Offset != -1 && EntriesOffset != -1 ? ((TArray<uint8>*)(__int64(Inventory) + Offset + EntriesOffset))->Num() : -1;
			Say(std::format("{} items", Count));
			return (int)(Count > 0 ? Pass : Wait);
		} });

		Steps.push_back({ "holds_pickaxe", 20.f, nullptr, []
		{
			auto Weapon = SelfTest::GetObjectProp(SelfTest::GetLocalPawn(), "CurrentWeapon");
			Say(Weapon ? Weapon->GetName() : "nothing in hand");
			return (int)(Weapon ? Pass : Wait);
		} });

		Steps.push_back(WalkStep("walk"));
		Steps.push_back(JumpStep("jump"));
		Steps.push_back(JumpStep("jump_again"));

		Steps.push_back({ "swing", 2.f, []
		{
			ActiveBefore = GetActive();
			Params("/Script/FortniteGame.FortPawn.PawnStartFire").Call(SelfTest::GetLocalPawn());
		}, []
		{
			auto New = FindNewActive();
			bool bDone = !New.empty() || Since(StepAt) > 1.7f;

			if (bDone)
				Params("/Script/FortniteGame.FortPawn.PawnStopFire").Call(SelfTest::GetLocalPawn());

			Say(New.empty() ? "no ability started" : New + " started");
			return (int)(!New.empty() ? Pass : bDone ? Fail : Wait);
		} });

		Steps.push_back({ "emote", 4.f, []
		{
			ActiveBefore = GetActive();
			auto Emote = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/Dances/EID_DanceMoves.EID_DanceMoves");
			Params("/Script/FortniteGame.FortPlayerController.ServerPlayEmoteItem").Set("EmoteAsset", Emote).Call(SelfTest::GetLocalPC());
			bLet = Emote != nullptr;
		}, []
		{
			auto New = FindNewActive();
			Say(!bLet ? "the dance isn't loaded in this game" : New.empty() ? "no ability started" : New + " started");
			return (int)(!bLet ? Skip : New.empty() ? Wait : Pass);
		} });

		Steps.push_back(JumpStep("jump_after_emote"));

		Steps.push_back({ "bus", 300.f, nullptr, []
		{
			int Phase = GetPhase();
			Say(std::format("phase {}", Phase));
			return (int)(Phase >= 3 ? Pass : Wait);
		} });

		Steps.push_back({ "jump_from_bus", 60.f, [] { NextTry = GetTickCount64() + 10000; Tries = 0; }, []
		{
			auto Pawn = SelfTest::GetLocalPawn();
			int Mode = Pawn ? SelfTest::GetMovementMode(Pawn) : -1;
			Say(std::format("asked {} times, movement mode {}", Tries, Mode));

			if (Tries > 0 && (Mode == 3 || Mode == 5 || Mode == 6))
				return (int)Pass;

			if (GetTickCount64() < NextTry || Tries >= 5)
				return (int)Wait;

			++Tries;
			NextTry = GetTickCount64() + 5000;

			// On the controller, or on newer versions on a part of it.
			static auto PartClass = FindObject<UClass>(L"/Script/FortniteGame.FortControllerComponent_Aircraft");
			auto PC = SelfTest::GetLocalPC();
			auto Part = PC && PartClass ? (UObject*)((AActor*)PC)->GetComponentByClass(PartClass) : nullptr;

			if (!Params("/Script/FortniteGame.FortPlayerControllerAthena.ServerAttemptAircraftJump").Call(PC))
				Params("/Script/FortniteGame.FortControllerComponent_Aircraft.ServerAttemptAircraftJump").Call(Part);

			return (int)Wait;
		} });

		Steps.push_back({ "landed", 180.f, nullptr, []
		{
			auto Pawn = SelfTest::GetLocalPawn();
			int Mode = Pawn ? SelfTest::GetMovementMode(Pawn) : -1;
			Say(std::format("movement mode {}, height {:.0f}", Mode, SelfTest::GetLocation(Pawn).Z));
			return (int)(Mode == 1 && Since(StepAt) > 3.f ? Pass : Mode == 4 ? Skip : Wait); // 4 is in the water
		} });

		Steps.push_back(WalkStep("walk_after_landing"));
		Steps.push_back(JumpStep("jump_after_landing"));

		Steps.push_back({ "opens_container", 30.f, []
		{
			static auto Class = FindObject<UClass>(L"/Script/FortniteGame.BuildingContainer");
			Container = nullptr;
			Tries = 0;
			NextTry = 0;

			if (!Class)
				return;

			auto Place = SelfTest::GetLocation(SelfTest::GetLocalPawn());
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
			double Best = 4000;

			for (int i = 0; i < All.Num(); ++i)
			{
				auto Where = SelfTest::GetLocation(All.at(i));

				if (Distance(Where, Place) < Best && std::abs(Where.Z - Place.Z) < 250 && GetContainerState(All.at(i)) == 0)
				{
					Best = Distance(Where, Place);
					Container = All.at(i);
				}
			}

			All.Free();
		}, []
		{
			if (!Container)
			{
				Say("none within 40 m on this floor");
				return (int)Skip;
			}

			if (!SelfTest::IsLive(Container))
			{
				Say("it's gone");
				return (int)Skip;
			}

			auto Place = SelfTest::GetLocation(SelfTest::GetLocalPawn()), Where = SelfTest::GetLocation(Container);
			double Way = Distance(Place, Where);
			Say(std::format("{} is {:.0f} units away, tried {} times", Container->GetName(), Way, Tries));

			if (GetContainerState(Container) == 1)
				return (int)(Tries ? Pass : Skip); // or somebody else was faster

			if (Way > 220)
			{
				if (Since(StepAt) > 20.f) // Something is in the way, that's not the container's fault.
					return (int)Skip;

				WalkX = (Where.X - Place.X) / Way;
				WalkY = (Where.Y - Place.Y) / Way;
				WalkUntil = GetTickCount64() + 300;
				return (int)Wait;
			}

			WalkUntil = 0;

			if (GetTickCount64() >= NextTry && Tries < 3)
			{
				++Tries;
				NextTry = GetTickCount64() + 2500;
				static auto PartClass = FindObject<UClass>(L"/Script/FortniteGame.FortControllerComponent_Interaction");
				auto PC = SelfTest::GetLocalPC();
				auto Part = PC && PartClass ? (UObject*)((AActor*)PC)->GetComponentByClass(PartClass) : nullptr;

				if (!Part || !Params("/Script/FortniteGame.FortControllerComponent_Interaction.ServerAttemptInteract").Set("ReceivingActor", Container).Call(Part))
					Params("/Script/FortniteGame.FortPlayerController.ServerAttemptInteract").Set("ReceivingActor", Container).Call(PC);
			}

			return (int)Wait;
		} });

		Steps.push_back({ "container_loot", 6.f, nullptr, []
		{
			static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortPickup");

			if (!Class || !SelfTest::IsLive(Container) || GetContainerState(Container) != 1)
			{
				Say("no container was opened");
				return (int)Skip;
			}

			auto Where = SelfTest::GetLocation(Container);
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
			int Near = 0;

			for (int i = 0; i < All.Num(); ++i)
				Near += Distance(SelfTest::GetLocation(All.at(i)), Where) < 700;

			All.Free();
			Say(std::format("{} items lie around it", Near));
			return (int)(Near ? Pass : Wait);
		} });
	}

	inline void Finish()
	{
		bFinished = true;
		int Failed = 0;

		for (auto& Step : Steps)
			Failed += Step.State == Fail || Step.State == Wait;

		Write();
		LOG_INFO(LogInit, "[PlayTest] finished, {} of {} checks failed or never came. Closing the game.", Failed, Steps.size());
		Sleep(500); // for the log
		TerminateProcess(GetCurrentProcess(), Failed ? 10 : 0);
	}

	inline void Decide(int State)
	{
		static const char* Names[] = { "WAIT", "PASS", "FAIL", "SKIP" };
		auto& Step = Steps[Index];
		Step.State = State;
		WalkUntil = 0;
		LOG_INFO(LogInit, "[PlayTest] {} {}: {}", Names[State], Step.Name, Step.Detail);

		// Without these nothing that follows can work.
		std::string Name = Step.Name;
		bool bStop = State == Fail && (Name == "joined" || Name == "bus" || Name == "jump_from_bus");
		++Index;
		StepAt = 0;
		PauseUntil = GetTickCount64() + (Name == "joined" ? 5000 : 700);
		Write();

		if (bStop || Index >= Steps.size())
			Finish();
	}

	// About every 100 ms.
	inline void Tick()
	{
		if (!IsOn() || bFinished)
			return;

		auto Time = GetTickCount64();

		if (!BeganAt)
		{
			BeganAt = StepAt = Time;
			BuildSteps();
			LOG_INFO(LogInit, "[PlayTest] a scripted player, {} checks.", Steps.size());
			Steps[0].Start();
			Write();
			return;
		}

		if (Time >= NextWrite)
		{
			NextWrite = Time + 5000;
			Write();
		}

		if (Time < PauseUntil)
			return;

		auto& Step = Steps[Index];
		std::string Name = Step.Name;

		// Dead, or between two bodies.
		if (!SelfTest::GetLocalPawn() && Name != "joined" && Name != "bus" && Name != "jump_from_bus" && Name != "landed")
		{
			Step.Detail = "the player has no body";

			if (StepAt == 0)
				StepAt = Time;

			if (Since(StepAt) > 10.f)
				Decide(Fail);

			return;
		}

		if (StepAt == 0)
		{
			StepAt = Time;

			if (Step.Start)
				Step.Start();

			return;
		}

		int State = Step.Look();

		if (State == Wait && Since(StepAt) > Step.Seconds)
			State = Fail;

		if (State != Wait)
			Decide(State);
	}

	// Every frame: a step in the direction the current check wants.
	inline void TickWalking()
	{
		static ULONGLONG Last = 0;
		auto Time = GetTickCount64();

		if (!IsOn() || bFinished || Time >= WalkUntil || Time == Last)
			return;

		Last = Time;
		auto Pawn = SelfTest::GetLocalPawn();
		static Params Push("/Script/Engine.Pawn.AddMovementInput");
		static int Offset = FindOffsetStruct("/Script/Engine.Pawn.AddMovementInput", "WorldDirection", false);

		if (!Pawn || !Push.Fn || Offset == -1)
			return;

		// This DLL is built once for all versions, and a direction is three floats or three doubles.
		if (Fortnite_Version >= 20)
		{
			double Way[3] = { WalkX, WalkY, 0 };
			memcpy(Push.Data.data() + Offset, Way, sizeof(Way));
		}
		else
		{
			float Way[3] = { (float)WalkX, (float)WalkY, 0 };
			memcpy(Push.Data.data() + Offset, Way, sizeof(Way));
		}

		Push.Set("ScaleValue", 1.f).Set("bForce", true).Call(Pawn);
	}
}
