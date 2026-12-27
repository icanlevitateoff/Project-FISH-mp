#pragma once

// 26.30: getting out of dumpsters and other hiding places. The way out is a key the hiding place should set up in the player's own
// game, and that never happens on our server: the player stays hidden and can't move (15:25 on 26 December). So the player's game
// (console part) watches the keys and tells the server, and the server ends the hiding and undoes whatever is left of it.

#include "reboot.h"
#include "bytecodedump26.h"
#include "KismetStringLibrary.h"
#include "selftest.h"
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace HidingProp26
{
	constexpr const char* HideAbility = "HidingProp_Hide";

	struct FAbility
	{
		std::string Name;
		int Handle = -1;
		std::vector<UObject*> Instances;
	};

	// The running abilities whose name holds this.
	inline std::vector<FAbility> GetRunning(UObject* ASC, const char* Part)
	{
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);
		static int ActiveOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int InstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "NonReplicatedInstances", false);
		static int ReplicatedOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ReplicatedInstances", false);
		std::vector<FAbility> Result;
		int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;

		if (ContainerOffset == -1 || !SpecStruct || ItemsOffset == -1 || AbilityOffset == -1 || HandleOffset == -1 || ActiveOffset == -1)
			return Result;

		auto& Items = *(TArray<uint8>*)((uint8*)ASC + ContainerOffset + ItemsOffset);

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Spec = (uint8*)Items.Data + (size_t)i * SpecStruct->GetPropertiesSize();
			auto Ability = *(UObject**)(Spec + AbilityOffset);

			if (!Ability || !Spec[ActiveOffset] || !Ability->GetName().contains(Part))
				continue;

			FAbility Found{ Ability->GetName(), *(int*)(Spec + HandleOffset) };

			for (int Offset : { InstancesOffset, ReplicatedOffset })
			{
				auto List = Offset != -1 ? (TArray<UObject*>*)(Spec + Offset) : nullptr;

				for (int j = 0; List && j < List->Num(); ++j)
				{
					if (List->at(j))
						Found.Instances.push_back(List->at(j));
				}
			}

			Result.push_back(Found);
		}

		return Result;
	}

	// Ends everything about hiding that still runs. Returns the names.
	inline std::string CancelAll(UObject* ASC)
	{
		std::string Names;

		for (auto& Ability : GetRunning(ASC, "HidingProp"))
		{
			Names += (Names.empty() ? "" : ", ") + Ability.Name;

			for (auto Instance : Ability.Instances)
				SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Instance);
		}

		return Names.empty() ? "nothing" : Names;
	}

	// Back on the ground when the way in had switched the walking off.
	inline bool FixMovement(UObject* Pawn)
	{
		auto Movement = SelfTest::GetObjectProp(Pawn, "CharacterMovement");

		if (!Movement || SelfTest::GetMovementMode(Pawn) != 0 /* MOVE_None */)
			return false;

		return SelfTest::Params("/Script/Engine.CharacterMovementComponent.SetMovementMode").Set<uint8>("NewMovementMode", 3 /* MOVE_Falling */).Call(Movement);
	}

	// ---- Server ---------------------------------------------------------------------------------------------------

	struct FHidden
	{
		UObject* ASC = nullptr;
		AActor* Pawn = nullptr;
		AActor* Prop = nullptr;
		int PawnIndex = -1, PropIndex = -1;
		FVector From{}; // where the player stood
		ULONGLONG Since = 0, StopAt = 0;
		int Step = 0;
	};

	inline std::map<UObject*, FHidden> Hidden; // by the player's controller

	inline bool IsStill(AActor* Actor, int Index)
	{
		return Actor && GetObjectByIndex(Index) == Actor && !Actor->IsActorBeingDestroyed();
	}

	inline void Stop(FHidden& State, const char* Why)
	{
		if (State.StopAt)
			return;

		State.StopAt = GetTickCount64();
		State.Step = 0;
		LOG_INFO(LogDev, "Hiding: {} wants out of {} after {} ms ({}).", State.Pawn->GetName(), IsStill(State.Prop, State.PropIndex) ? State.Prop->GetName() : "it", State.StopAt - State.Since, Why);
	}

	// A player uses something. True if that was the way out, and nothing else should happen.
	inline bool Use(AController* Controller, AActor* Actor)
	{
		static bool bSupported = std::abs(Fortnite_Version - 26.30) < 0.001;
		static auto PropClass = bSupported ? FindObject<UClass>(L"/Script/FortniteGame.FortHidingProp") : nullptr;

		if (!PropClass || !Actor || !Actor->IsA(PropClass))
			return false;

		auto Pawn = (AActor*)Controller->GetPawn();
		auto ASC = SelfTest::GetObjectProp(SelfTest::GetObjectProp(Controller, "PlayerState"), "AbilitySystemComponent");

		if (!Pawn || !ASC)
			return false;

		auto Known = Hidden.find(Controller);

		if (Known != Hidden.end() && Known->second.Pawn == Pawn && !GetRunning(ASC, HideAbility).empty())
		{
			if (GetTickCount64() - Known->second.Since > 1000)
				Stop(Known->second, "used it again");

			return true;
		}

		FHidden State;
		State.ASC = ASC;
		State.Pawn = Pawn;
		State.Prop = Actor;
		State.PawnIndex = Pawn->InternalIndex;
		State.PropIndex = Actor->InternalIndex;
		State.From = Pawn->GetActorLocation();
		State.Since = GetTickCount64();
		Hidden[Controller] = State;
		return false;
	}

	// Called for every request of a player's game.
	inline void WatchCancel(UObject* Object, UFunction* Function, void* Parameters)
	{
		static auto CancelFn = FindObject<UFunction>(L"/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility");

		if (Hidden.empty() || !CancelFn || Function != CancelFn || !Parameters)
			return;

		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility", "AbilityToCancel", false);

		for (auto& [Controller, State] : Hidden)
		{
			if (State.ASC != Object || HandleOffset == -1 || !IsStill(State.Pawn, State.PawnIndex))
				continue;

			for (auto& Ability : GetRunning(State.ASC, HideAbility))
			{
				if (Ability.Handle == *(int*)((uint8*)Parameters + HandleOffset))
					Stop(State, "their game asked");
			}
		}
	}

	// The game's own message for it.
	inline void SendStop(AActor* To, AActor* Pawn)
	{
		constexpr const char* Path = "/Script/GameplayAbilities.AbilitySystemBlueprintLibrary.SendGameplayEventToActor";
		static auto Library = FindObject<UObject>("/Script/GameplayAbilities.Default__AbilitySystemBlueprintLibrary");
		static int Tag = UKismetStringLibrary::Conv_StringToName(L"Event.Athena.HidingProp.StopHiding").ComparisonIndex.Value; // 4 bytes in 26.30
		static int PayloadOffset = FindOffsetStruct(Path, "Payload", false);
		static int TagOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayEventData", "EventTag", false);
		static int InstigatorOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayEventData", "Instigator", false);
		static int TargetOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayEventData", "Target", false);
		SelfTest::Params Send(Path);

		if (!Library || !Send.Fn || PayloadOffset == -1 || TagOffset == -1 || InstigatorOffset == -1 || TargetOffset == -1)
			return;

		auto Payload = Send.Data.data() + PayloadOffset;
		*(int*)(Payload + TagOffset) = Tag;
		*(AActor**)(Payload + InstigatorOffset) = Pawn;
		*(AActor**)(Payload + TargetOffset) = To;
		Send.Set<AActor*>("Actor", To).Set<int>("EventTag", Tag).Call(Library);
	}

	// Takes off what the way in put on the player and nothing took off again.
	inline int RemoveEffects(UObject* ASC)
	{
		static TArray<int> Tags; // FGameplayTagContainer starts with this list
		SelfTest::Params Remove("/Script/GameplayAbilities.AbilitySystemComponent.RemoveActiveEffectsWithGrantedTags");

		if (Tags.Num() == 0)
		{
			for (auto Name : { L"Granted.Athena.EnvItem.HidingProp.GettingInProp", L"Granted.Athena.EnvItem.HidingProp", L"Gameplay.Action.Player.PreventMove", L"Gameplay.Action.Player.PreventJump" })
				Tags.Add(UKismetStringLibrary::Conv_StringToName(Name).ComparisonIndex.Value);
		}

		int Offset = Remove.Fn ? FindOffsetStruct(Remove.Path, "Tags", false) : -1;

		if (Offset == -1)
			return -1;

		memcpy(Remove.Data.data() + Offset, &Tags, sizeof(Tags));
		Remove.Call(ASC);
		return Remove.Get<int>("ReturnValue", -1);
	}

	// Returns true once there is nothing left to do.
	inline bool TickPlayer(FHidden& State)
	{
		if (!IsStill(State.Pawn, State.PawnIndex) || GetObjectByIndex(State.ASC->InternalIndex) != State.ASC)
			return true;

		auto Time = GetTickCount64();
		bool bProp = IsStill(State.Prop, State.PropIndex);

		if (!State.StopAt)
		{
			if (Time - State.Since < 2000)
				return false;

			if (static bool bDumped = false; !bDumped && bProp) // their scripts, to do it the game's way later
			{
				bDumped = true;
				BytecodeDump26::DumpClass(State.Prop, true);

				for (auto& Ability : GetRunning(State.ASC, "HidingProp"))
				{
					if (!Ability.Instances.empty())
						BytecodeDump26::DumpClass(Ability.Instances[0], true);
				}
			}

			if (!bProp)
				Stop(State, "it's gone");
			else if (GetRunning(State.ASC, HideAbility).empty())
			{
				Stop(State, "the game ended it");
				State.Step = 2;
			}

			return false;
		}

		if (Time - State.StopAt < (ULONGLONG)State.Step * 350)
			return false;

		if (State.Step == 0)
		{
			SendStop(State.Pawn, State.Pawn);

			if (bProp)
				SendStop(State.Prop, State.Pawn);
		}
		else if (State.Step == 1)
		{
			if (GetRunning(State.ASC, HideAbility).empty())
			{
				LOG_INFO(LogDev, "Hiding: the game's own message ended it.");
			}
			else
			{
				LOG_INFO(LogDev, "Hiding: the game's own message didn't end it, so we end {}.", CancelAll(State.ASC));
			}
		}
		else
		{
			std::string Left = CancelAll(State.ASC);
			int Effects = RemoveEffects(State.ASC);
			static int HiddenOffset = State.Pawn->GetOffset("bHidden", false);
			static auto HiddenMask = GetFieldMask(State.Pawn->GetProperty("bHidden", false));
			bool bHidden = HiddenOffset != -1 && State.Pawn->ReadBitfieldValue(HiddenOffset, HiddenMask), bMoves = FixMovement(State.Pawn);

			if (bHidden)
				SelfTest::Params("/Script/Engine.Actor.SetActorHiddenInGame").Set<bool>("bNewHidden", false).Call(State.Pawn);

			// Not left inside it: back to where they got in.
			auto At = State.Pawn->GetActorLocation();
			auto Where = bProp ? State.Prop->GetActorLocation() : At;
			bool bInside = bProp && std::hypot((double)(At.X - Where.X), (double)(At.Y - Where.Y)) < 90;

			if (bInside)
				State.Pawn->TeleportTo(State.From, State.Pawn->GetActorRotation());

			LOG_INFO(LogDev, "Hiding: {} is out. Still ran: {}; effects taken off: {}; was hidden {}, was held {}, put back outside {}.", State.Pawn->GetName(), Left, Effects, bHidden, bMoves, bInside);
			return true;
		}

		++State.Step;
		return false;
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;

		if (Hidden.empty() || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 100;
		std::erase_if(Hidden, [](auto& Entry) { return TickPlayer(Entry.second); });
	}

	// ---- The player's game ----------------------------------------------------------------------------------------

	// Jump or interact was pressed since the last look. For zipline26.h too: looking a second time would miss short taps.
	inline bool bLeavePressed = false;

	inline void TickLocal()
	{
		static ULONGLONG NextLook = 0, InSince = 0, AskAt = 0, ForceAt = 0;
		static bool bWasDown = false;
		static int Handle = -1;

		if (!HasLateFixes())
			return;

		// The lowest bit: pressed since the last look, so a short tap counts too.
		DWORD Process = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &Process);
		bool bDown = false;

		for (int Key : { VK_SPACE, (int)'E', (int)'F' })
			bDown = (GetAsyncKeyState(Key) & 0x8001) != 0 || bDown;

		bDown = bDown && Process == GetCurrentProcessId();
		bool bPressed = bDown && !bWasDown;
		bWasDown = bDown;
		bLeavePressed = bPressed;
		auto Time = GetTickCount64();

		if (Fortnite_Version < 26 || Time < NextLook && !bPressed && !AskAt && !ForceAt) // before 26, hiding works by itself
			return;

		NextLook = Time + 300;
		auto ASC = SelfTest::GetASC();
		auto Running = ASC ? GetRunning(ASC, HideAbility) : std::vector<FAbility>();

		if (Running.empty())
		{
			if (InSince)
				LOG_INFO(LogInit, "[Hiding] out after {} ms, movement mode {}.", Time - InSince, SelfTest::GetLocalPawn() ? (int)SelfTest::GetMovementMode(SelfTest::GetLocalPawn()) : -1);

			InSince = AskAt = ForceAt = 0;
			return;
		}

		if (!InSince)
		{
			InSince = Time;
			Handle = Running[0].Handle;
			LOG_INFO(LogInit, "[Hiding] in a hiding place ({}).", Running[0].Name);
			return;
		}

		// The game's own way out goes first.
		if (bPressed && !AskAt && !ForceAt && Time - InSince > 1000)
		{
			auto JumpOut = SelfTest::FindAbility("HidingProp_JumpOut");
			bool bStarted = SelfTest::TryActivate(JumpOut);
			AskAt = Time + (bStarted ? 1000 : 1);
			LOG_INFO(LogInit, "[Hiding] key pressed: the game's jump out {}.", !JumpOut.Spec ? "isn't there" : bStarted ? "starts" : "refuses");
			return;
		}

		if (AskAt && Time >= AskAt)
		{
			AskAt = 0;
			ForceAt = Time + 1500;
			bool bAsked = SelfTest::Params("/Script/GameplayAbilities.AbilitySystemComponent.ServerCancelAbility").Set<int>("AbilityToCancel", Handle).Call(ASC);
			LOG_INFO(LogInit, "[Hiding] asked the server to let us out: {}.", bAsked);
			return;
		}

		// The server is done by now, but this side didn't hear of it.
		if (ForceAt && Time >= ForceAt)
		{
			ForceAt = 0;
			auto Ended = CancelAll(ASC);
			auto Pawn = SelfTest::GetLocalPawn();
			bool bMoves = Pawn && FixMovement(Pawn);
			LOG_INFO(LogInit, "[Hiding] still in it here, so we ended {}; was held {}.", Ended, bMoves);
		}
	}
}
