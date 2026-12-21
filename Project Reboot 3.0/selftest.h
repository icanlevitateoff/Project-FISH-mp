#pragma once

// console.dll (client) self-test, started with F9 or the "selftest" command. Runs a fixed sequence of basic actions
// on the local player and logs "[SelfTest] PASS/FAIL ..." lines plus one summary line to console.log.
// Also polls a command file (%TEMP%\FishMP\cmd.txt) so a remote helper can run console commands or the self-test
// without anyone touching the keyboard; each line is run once and the file is then deleted.

#include "reboot.h"
#include "KismetSystemLibrary.h"
#include "GameplayStatics.h"
#include <vector>
#include <string>
#include <functional>
#include <fstream>
#include <filesystem>

namespace SelfTest
{
	inline UObject* GameViewport = nullptr;

	// ---- Small reflection helpers -------------------------------------------------------------------------------

	inline UObject* GetObjectProp(UObject* Object, const std::string& Name)
	{
		if (!Object)
			return nullptr;

		int Offset = Object->GetOffset(Name, false);
		return Offset == -1 ? nullptr : Object->Get<UObject*>(Offset);
	}

	struct Params
	{
		std::string Path;
		UFunction* Fn = nullptr;
		std::vector<uint8> Data;

		Params(const std::string& InPath) : Path(InPath)
		{
			Fn = FindObject<UFunction>(InPath);

			if (Fn)
				Data.resize(((UStruct*)Fn)->GetPropertiesSize() + 32, 0);
		}

		template <typename T>
		Params& Set(const std::string& Name, const T& Value)
		{
			int Offset = Fn ? FindOffsetStruct(Path, Name, false) : -1;

			if (Offset != -1 && Offset + sizeof(T) <= Data.size())
				*(T*)(Data.data() + Offset) = Value;

			return *this;
		}

		template <typename T>
		T Get(const std::string& Name, T Default = T())
		{
			int Offset = Fn ? FindOffsetStruct(Path, Name, false) : -1;
			return Offset == -1 || Offset + sizeof(T) > Data.size() ? Default : *(T*)(Data.data() + Offset);
		}

		bool Call(UObject* Object)
		{
			if (!Fn || !Object)
				return false;

			Object->ProcessEvent(Fn, Data.data());
			return true;
		}
	};

	inline UObject* GetLocalPC()
	{
		auto LocalPlayer = GetLocalPlayer();
		return LocalPlayer ? GetObjectProp(LocalPlayer, "PlayerController") : nullptr;
	}

	inline UObject* GetLocalPawn()
	{
		auto PC = GetLocalPC();
		auto Pawn = GetObjectProp(PC, "AcknowledgedPawn");
		return Pawn ? Pawn : GetObjectProp(PC, "Pawn");
	}

	struct Loc3 { double X = 0, Y = 0, Z = 0; };

	// console.dll is built once for all versions, so read K2_GetActorLocation's result as doubles on UE5 builds.
	inline Loc3 GetLocation(UObject* Actor)
	{
		Loc3 Result;
		Params P("/Script/Engine.Actor.K2_GetActorLocation");

		if (!Actor || !P.Call(Actor))
			return Result;

		int Offset = FindOffsetStruct(P.Path, "ReturnValue", false);

		if (Offset == -1)
			return Result;

		auto Base = P.Data.data() + Offset;

		if (Fortnite_Version >= 20)
			Result = { ((double*)Base)[0], ((double*)Base)[1], ((double*)Base)[2] };
		else
			Result = { ((float*)Base)[0], ((float*)Base)[1], ((float*)Base)[2] };

		return Result;
	}

	inline uint8 GetMovementMode(UObject* Pawn)
	{
		auto Movement = GetObjectProp(Pawn, "CharacterMovement");
		int Offset = Movement ? Movement->GetOffset("MovementMode", false) : -1;
		return Offset == -1 ? 0 : Movement->Get<uint8>(Offset);
	}

	inline UObject* GetASC()
	{
		auto PC = GetLocalPC();
		auto PlayerState = GetObjectProp(PC, "PlayerState");
		return GetObjectProp(PlayerState, "AbilitySystemComponent");
	}

	struct SpecInfo { std::string Name; void* Spec = nullptr; int Handle = -1; };

	inline std::vector<SpecInfo> GetAbilities()
	{
		std::vector<SpecInfo> Result;
		auto ASC = GetASC();

		if (!ASC)
			return Result;

		static int ContainerOffset = ASC->GetOffset("ActivatableAbilities", false);
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);

		if (ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || HandleOffset == -1)
			return Result;

		int SpecSize = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Spec = (uint8*)Items.Data + (size_t)i * SpecSize;
			auto Ability = *(UObject**)(Spec + AbilityOffset);
			Result.push_back({ Ability ? Ability->GetName() : "null", Spec, *(int*)(Spec + HandleOffset) });
		}

		return Result;
	}

	inline SpecInfo FindAbility(const std::string& Part)
	{
		for (auto& Info : GetAbilities())
		{
			if (Info.Name.find(Part) != std::string::npos)
				return Info;
		}

		return {};
	}

	inline bool TryActivate(const SpecInfo& Info)
	{
		if (!Info.Spec)
			return false;

		Params P("/Script/GameplayAbilities.AbilitySystemComponent.TryActivateAbility");
		P.Set("AbilityToActivate", Info.Handle).Set("bAllowRemoteActivation", true).Call(GetASC());
		return P.Get<bool>("ReturnValue", false);
	}

	inline void Command(const std::wstring& Cmd)
	{
		UKismetSystemLibrary::ExecuteConsoleCommand(GameViewport, Cmd.c_str(), nullptr);
	}

	// ---- State dump (F10) -------------------------------------------------------------------------------------
	// For when actions lock up: what the client thinks is in hand, which tags it owns, what's active.
	inline void DumpState()
	{
		auto Pawn = GetLocalPawn();
		auto Weapon = GetObjectProp(Pawn, "CurrentWeapon");
		auto Loc = GetLocation(Pawn);

		Params CanJump("/Script/Engine.Character.CanJump");
		CanJump.Call(Pawn);

		LOG_INFO(LogInit, "[State] pawn {} at ({:.0f}, {:.0f}, {:.0f}), movement mode {}, CanJump {}, weapon {}", Pawn ? Pawn->GetName() : "none",
			Loc.X, Loc.Y, Loc.Z, GetMovementMode(Pawn), CanJump.Get<bool>("ReturnValue", false), Weapon ? Weapon->GetName() : "none");

		std::string Active;

		{
			auto ASC = GetASC();
			static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

			for (auto& A : GetAbilities())
			{
				if (ActiveCountOffset != -1 && *((uint8*)A.Spec + ActiveCountOffset) > 0)
					Active += (Active.empty() ? "" : ", ") + A.Name;
			}
		}

		LOG_INFO(LogInit, "[State] active abilities: {}", Active.empty() ? "none" : Active);

		// Owned tags were read here, but the returned container held garbage names and one crashed the game; removed.

	}

	// ---- The test sequence --------------------------------------------------------------------------------------

	struct Step
	{
		std::string Name;
		float Delay; // seconds to wait after Start before Check
		std::function<void()> Start;
		std::function<int()> Check; // 1 pass, 0 fail, -1 skipped
		std::string Detail;
	};

	// SEH-guarded. Nothing with a destructor may live in this frame.
	inline bool TryRefreshAbilitySystem(void(__fastcall* Fn)(UObject*), UObject* Pawn)
	{
		__try
		{
			Fn(Pawn);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// 26.30: Space won't open the glider early. The game's check needs the pawn's cached ability system component,
	// which it copies from the PlayerState and leaves null if the pawn got here first (ours spawns at the bus jump).
	// While falling: ask the game to copy it again if it is missing, and log what the check sees on each Space press.
	inline void TickGlider()
	{
		static bool bSpaceWasDown = false;
		bool bSpace = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
		bool bPressed = bSpace && !bSpaceWasDown;
		bSpaceWasDown = bSpace;

		if (std::abs(Fortnite_Version - 26.30) > 0.001)
			return;

		auto Pawn = GetLocalPawn();
		static int SkydivingOffset = -1, ParachuteOffset = -1, ASCOffset = -1;
		static uint8 SkydivingMask = 0, ParachuteMask = 0;

		if (!Pawn)
			return;

		if (SkydivingOffset == -1)
		{
			int Offset = Pawn->GetOffset("bIsSkydiving", false);
			ParachuteOffset = Pawn->GetOffset("bIsParachuteOpen", false);
			ASCOffset = Pawn->GetOffset("AbilitySystemComponent", false);

			if (Offset == -1 || ParachuteOffset == -1) // not a Fortnite pawn (yet)
				return;

			SkydivingMask = GetFieldMask(Pawn->GetProperty("bIsSkydiving", false));
			ParachuteMask = GetFieldMask(Pawn->GetProperty("bIsParachuteOpen", false));
			SkydivingOffset = Offset;
		}

		// The spectator pawn has none of these fields.
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (!FortPawnClass || !Pawn->IsA(FortPawnClass) || !Pawn->ReadBitfieldValue(SkydivingOffset, SkydivingMask))
			return;

		if (ASCOffset == -1)
			ASCOffset = 0x12a0;

		auto PlayerState = GetObjectProp(Pawn, "PlayerState");
		auto StateASC = GetObjectProp(PlayerState, "AbilitySystemComponent");
		static UObject* LastRefreshed = nullptr;

		if (!Pawn->Get<UObject*>(ASCOffset) && StateASC && LastRefreshed != Pawn)
		{
			LastRefreshed = Pawn;
			bool bRan = TryRefreshAbilitySystem((void(__fastcall*)(UObject*))(__int64(GetModuleHandleW(0)) + 0x1DD2770), Pawn);
			LOG_INFO(LogInit, "[Glider] the pawn had no ability system, refresh {}: now {}.", bRan ? "ran" : "crashed", Pawn->Get<UObject*>(ASCOffset) ? "set" : "still null");
		}

		if (bPressed)
		{
			LOG_INFO(LogInit, "[Glider] Space while skydiving: pawn {}, PlayerState {}, its ability system {}, the pawn's {}, parachute open {}, movement mode {}, movement modifiers {}.",
				Pawn->GetName(), PlayerState ? "set" : "null", StateASC ? "set" : "null", Pawn->Get<UObject*>(ASCOffset) ? "set" : "null",
				Pawn->ReadBitfieldValue(ParachuteOffset, ParachuteMask), (int)GetMovementMode(Pawn), Pawn->Get<int>(0xa58));
		}
	}

	inline std::vector<Step> Steps;
	inline int StepIndex = -1;
	inline ULONGLONG StepDue = 0;
	inline bool bStarted = false;
	inline int Passed = 0, Failed = 0, Skipped = 0;
	inline std::string FailedNames;

	// Scratch values shared between a step's Start and Check.
	inline double StartZ = 0;
	inline uint8 SeenMode = 0;
	inline UObject* DoorActor = nullptr;
	inline bool bDoorWasOpen = false;
	inline int DoorOffset = -1;
	inline uint8 DoorMask = 0;

	inline Step* Current() { return StepIndex >= 0 && StepIndex < (int)Steps.size() ? &Steps[StepIndex] : nullptr; }

	inline void Detail(const std::string& Text)
	{
		if (auto S = Current())
			S->Detail = Text;
	}

	inline std::vector<Step> BuildSteps()
	{
		std::vector<Step> S;

		S.push_back({ "info", 0.f, [] {
			auto Pawn = GetLocalPawn();
			auto Abilities = GetAbilities();
			std::string Names;

			for (auto& A : Abilities)
				Names += (Names.empty() ? "" : ", ") + A.Name;

			auto Loc = GetLocation(Pawn);
			LOG_INFO(LogInit, "[SelfTest] pawn {} at ({:.0f}, {:.0f}, {:.0f}), movement mode {}, {} abilities: {}", Pawn ? Pawn->GetName() : "none",
				Loc.X, Loc.Y, Loc.Z, GetMovementMode(Pawn), Abilities.size(), Names);

			// Client-side inventory, to see what the quickbar can use.
			auto PC = GetLocalPC();
			auto Inventory = GetObjectProp(PC, "WorldInventory");
			int InventoryOffset = Inventory ? Inventory->GetOffset("Inventory", false) : -1;
			static int EntriesOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ReplicatedEntries", false);
			static auto EntryStruct = FindObject<UStruct>(L"/Script/FortniteGame.FortItemEntry");
			static int DefOffset = FindOffsetStruct("/Script/FortniteGame.FortItemEntry", "ItemDefinition", false);

			if (InventoryOffset != -1 && EntriesOffset != -1 && EntryStruct && DefOffset != -1)
			{
				auto& Entries = *(TArray<uint8>*)(__int64(Inventory) + InventoryOffset + EntriesOffset);
				int Size = EntryStruct->GetPropertiesSize();
				std::string Items;

				for (int i = 0; i < Entries.Num(); ++i)
				{
					auto Def = *(UObject**)((uint8*)Entries.Data + (size_t)i * Size + DefOffset);
					Items += (Items.empty() ? "" : ", ") + (Def ? Def->GetName() : std::string("null"));
				}

				LOG_INFO(LogInit, "[SelfTest] client inventory ({}): {}", Entries.Num(), Items);
			}
			else
				LOG_INFO(LogInit, "[SelfTest] client inventory not readable (WorldInventory {}).", __int64(Inventory));
		}, [] { return GetLocalPawn() ? 1 : 0; } });

		auto JumpStep = [](const std::string& Name) {
			return Step{ Name, 0.3f, [] {
				auto Pawn = GetLocalPawn();
				StartZ = GetLocation(Pawn).Z;
				Params("/Script/Engine.Character.Jump").Call(Pawn);
			}, [] {
				auto Pawn = GetLocalPawn();
				Params("/Script/Engine.Character.StopJumping").Call(Pawn);
				double Rise = GetLocation(Pawn).Z - StartZ;
				auto Mode = GetMovementMode(Pawn);
				Detail(std::format("rose {:.0f} units, movement mode {}", Rise, Mode));
				return Rise > 20 || Mode == 3 /* falling */ ? 1 : 0;
			} };
		};

		S.push_back(JumpStep("jump"));

		S.push_back({ "sprint", 1.0f, [] {
			auto Sprint = FindAbility("TacticalSprint");

			if (!Sprint.Spec)
				Sprint = FindAbility("Sprint");

			Detail(Sprint.Spec ? std::format("{}: TryActivateAbility {}", Sprint.Name, TryActivate(Sprint)) : "no sprint ability on the client");
		}, [] { return Current()->Detail.find("true") != std::string::npos ? 1 : 0; } });

		// Slide is not activated directly: it needs input event data, and a bare activation left it stuck on the server.
		S.push_back({ "slide", 0.f, [] {
			auto Slide = FindAbility("Slide");
			Detail(Slide.Spec ? Slide.Name + " is granted (try sliding by hand)" : "no slide ability on the client");
		}, [] { return Current()->Detail.find("granted") != std::string::npos ? 1 : 0; } });

		S.push_back(JumpStep("jump-after-slide"));

		S.push_back({ "emote", 1.0f, [] {
			auto Emote = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/Dances/EID_DanceMoves.EID_DanceMoves");

			Params P("/Script/FortniteGame.FortPlayerController.ServerPlayEmoteItem");
			bool bSent = Emote && P.Set("EmoteAsset", Emote).Call(GetLocalPC());
			Detail(std::format("emote asset {}, RPC sent {} (check reboot.log for the server side)", Emote ? "found" : "missing", bSent));
		}, [] { return Current()->Detail.find("sent true") != std::string::npos ? 1 : 0; } });

		S.push_back({ "door", 1.5f, [] {
			DoorActor = nullptr;
			auto Pawn = GetLocalPawn();
			auto Loc = GetLocation(Pawn);
			static auto BuildingSMActorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingSMActor");
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BuildingSMActorClass);
			double Best = 1500;

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);
				auto L = GetLocation(Actor);
				double D = std::sqrt((L.X - Loc.X) * (L.X - Loc.X) + (L.Y - Loc.Y) * (L.Y - Loc.Y) + (L.Z - Loc.Z) * (L.Z - Loc.Z));

				if (D < Best && Actor->GetOffset("bDoorOpen", false) != -1)
				{
					Best = D;
					DoorActor = Actor;
				}
			}

			Actors.Free();

			if (!DoorActor)
			{
				Detail("no door within 15 m");
				return;
			}

			DoorOffset = DoorActor->GetOffset("bDoorOpen", false);
			DoorMask = GetFieldMask(DoorActor->GetProperty("bDoorOpen", false));
			bDoorWasOpen = DoorActor->ReadBitfieldValue(DoorOffset, DoorMask);

			static auto InteractionClass = FindObject<UClass>(L"/Script/FortniteGame.FortControllerComponent_Interaction");
			auto Interaction = InteractionClass ? ((AActor*)GetLocalPC())->GetComponentByClass(InteractionClass) : nullptr;
			bool bSent = Interaction && Params("/Script/FortniteGame.FortControllerComponent_Interaction.ServerAttemptInteract")
				.Set("ReceivingActor", (UObject*)DoorActor).Call(Interaction);

			Detail(std::format("{} at {:.0f} units, was {}, RPC sent {}", DoorActor->GetName(), Best, bDoorWasOpen ? "open" : "closed", bSent));
		}, [] {
			if (!DoorActor)
				return -1;

			bool bNow = DoorActor->ReadBitfieldValue(DoorOffset, DoorMask);
			Current()->Detail += std::format(", now {} on the client", bNow ? "open" : "closed");
			return bNow != bDoorWasOpen ? 1 : 0;
		} });

		S.push_back({ "players-left", 0.f, [] {
			auto GameState = GetObjectProp((UObject*)GetWorld(), "GameState");
			int PlayersLeftOffset = GameState ? GameState->GetOffset("PlayersLeft", false) : -1;
			int BotsLeftOffset = GameState ? GameState->GetOffset("PlayerBotsLeft", false) : -1;
			Detail(std::format("PlayersLeft {}, PlayerBotsLeft {}", PlayersLeftOffset == -1 ? -1 : GameState->Get<int>(PlayersLeftOffset),
				BotsLeftOffset == -1 ? -1 : GameState->Get<int>(BotsLeftOffset)));
		}, [] { return Current()->Detail.find("PlayersLeft 1,") == std::string::npos && Current()->Detail.find("PlayersLeft 0,") == std::string::npos ? 1 : 0; } });

		return S;
	}

	inline void Begin()
	{
		Steps = BuildSteps();
		StepIndex = -1;
		Passed = Failed = Skipped = 0;
		FailedNames.clear();
		bStarted = true;
		StepDue = 0;
		LOG_INFO(LogInit, "[SelfTest] starting ({} steps).", Steps.size());
	}

	// Called from the game thread (console.dll's ProcessEvent hook) about every 100 ms.
	inline void Tick()
	{
		if (!bStarted || GetTickCount64() < StepDue)
			return;

		if (auto S = Current())
		{
			int Result = S->Check ? S->Check() : 1;
			(Result > 0 ? Passed : Result == 0 ? Failed : Skipped)++;

			if (Result == 0)
				FailedNames += (FailedNames.empty() ? "" : ", ") + S->Name;

			LOG_INFO(LogInit, "[SelfTest] {} {}{}{}", Result > 0 ? "PASS" : Result == 0 ? "FAIL" : "SKIP", S->Name, S->Detail.empty() ? "" : ": ", S->Detail);
		}

		StepIndex++;

		if (StepIndex >= (int)Steps.size())
		{
			bStarted = false;
			LOG_INFO(LogInit, "[SelfTest] SELFTEST {}/{} passed{}{}", Passed, Passed + Failed, Skipped ? std::format(" ({} skipped)", Skipped) : "",
				FailedNames.empty() ? "" : ": FAIL " + FailedNames);
			return;
		}

		auto S = Current();

		if (!GetLocalPawn() && S->Name != "info")
		{
			S->Detail = "no pawn";
			StepDue = 0;
			return;
		}

		if (S->Start)
			S->Start();

		StepDue = GetTickCount64() + (ULONGLONG)(S->Delay * 1000);
	}

	// ---- Command file -------------------------------------------------------------------------------------------

	inline std::filesystem::path CommandFile()
	{
		wchar_t Temp[MAX_PATH] = {};
		GetTempPathW(MAX_PATH, Temp);
		return std::filesystem::path(Temp) / L"FishMP" / L"cmd.txt";
	}

	// Returns lines to run; "selftest" and "dev on"/"dev off" are handled by the caller like typed commands.
	inline std::vector<std::wstring> PollCommandFile()
	{
		std::vector<std::wstring> Lines;
		std::error_code Error;
		auto Path = CommandFile();

		if (!std::filesystem::exists(Path, Error))
			return Lines;

		{
			std::wifstream File(Path);
			std::wstring Line;

			while (std::getline(File, Line))
			{
				while (!Line.empty() && (Line.back() == L'\r' || iswspace(Line.back()))) Line.pop_back();

				if (!Line.empty())
					Lines.push_back(Line);
			}
		}

		std::filesystem::remove(Path, Error);
		return Lines;
	}
}
