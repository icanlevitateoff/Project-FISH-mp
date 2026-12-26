#pragma once

// 26.30, server: getting off a zipline or ascender early. The game leaves the low gravity and the soft landing to abilities that
// the player's own game starts when it lets go. On ascenders it never asks for them, so the fall hurt (20:24 on 26 December, it
// killed). So nobody takes fall damage until they have landed, and if the player's game didn't start the ability, we do.
// (-nozipexit turns it off.)

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include "ascender26.h"
#include "bytecodedump26.h"
#include "hidingprop26.h"
#include "KismetStringLibrary.h"
#include "selftest.h"
#include <map>
#include <string>

namespace ZipExit26
{
	struct FRider
	{
		UObject* Pawn = nullptr;
		int PawnIndex = -1;
		UObject* State = nullptr;
		int StateIndex = -1;
		bool bRiding = false, bImmune = false, bChecked = true;
		ULONGLONG OffAt = 0;
		std::string Zipline;
	};

	inline std::map<UObject*, FRider> Riders; // by the player's controller

	// The game's check for fall damage asks the player's ability system for this tag.
	inline bool SetImmune(UObject* PlayerState, bool bImmune)
	{
		static auto Library = FindObject<UObject>("/Script/GameplayAbilities.Default__AbilitySystemBlueprintLibrary");
		static TArray<int> Tags; // FGameplayTagContainer starts with this list, and names take 4 bytes in this exe
		SelfTest::Params Change(std::string("/Script/GameplayAbilities.AbilitySystemBlueprintLibrary.") + (bImmune ? "AddLooseGameplayTags" : "RemoveLooseGameplayTags"));
		int Offset = Change.Fn ? FindOffsetStruct(Change.Path, "GameplayTags", false) : -1;

		if (Tags.Num() == 0)
			Tags.Add(UKismetStringLibrary::Conv_StringToName(L"Gameplay.Status.ImmuneFallingDamage").ComparisonIndex.Value);

		if (!Library || Offset == -1)
			return false;

		memcpy(Change.Data.data() + Offset, &Tags, sizeof(Tags));
		Change.Set<UObject*>("Actor", PlayerState).Call(Library);
		return Change.Get<bool>("ReturnValue", false);
	}

	inline void EndImmunity(FRider& Rider, const char* Why)
	{
		if (!Rider.bImmune)
			return;

		Rider.bImmune = false;

		if (GetObjectByIndex(Rider.StateIndex) != Rider.State)
			return;

		bool bDone = SetImmune(Rider.State, false);
		static FLogBudget Budget{ 40 };

		if (Budget.Take())
			LOG_INFO(LogDev, "Zipline exit: fall damage is back on after {} ms ({}): {}.", GetTickCount64() - Rider.OffAt, Why, bDone);
	}

	// The ability that makes a jump off a zipline float.
	inline void StartFloating(UAbilitySystemComponent* ASC, FRider& Rider)
	{
		static auto KeyStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.PredictionKey");
		static FLogBudget Budget{ 40 };
		std::string Known, Running;
		int Handle = 0;

		for (auto& Ability : HidingProp26::GetRunning(ASC, ""))
		{
			if (Ability.Name.contains("ZipLine") || Ability.Name.contains("Ascender") || Ability.Name.contains("Immunity"))
				Running += " " + Ability.Name;
		}

		LoopSpecs(ASC, [&](FGameplayAbilitySpec* Spec) {
			auto Ability = Spec->GetAbility();
			auto Name = Ability ? Ability->GetName() : "";

			if (!Name.contains("ZipLine") && !Name.contains("Ascender"))
				return;

			Known += " " + Name;
			BytecodeDump26::DumpClass(Ability, true); // once per run: how the game does it

			if (Name.contains("GA_Athena_ZipLine_Jump"))
				Handle = Spec->GetHandle().Handle;
		});

		bool bNeeded = !Running.contains("ZipLine_Jump") && !Running.contains("ReachedEnd") && !Running.contains("Ascender_Smash"), bStarted = false;

		if (bNeeded && Handle && KeyStruct)
		{
			FGameplayAbilitySpecHandle SpecHandle{ Handle };
			UObject* Instance = nullptr;
			int KeySize = KeyStruct->GetPropertiesSize();

			// An empty prediction key: the server starts it and tells the client.
			if (KeySize == 0x10 && UAbilitySystemComponent::InternalTryActivateAbilityOriginal)
				bStarted = UAbilitySystemComponent::InternalTryActivateAbilityOriginal(ASC, SpecHandle, PadHex10{}, &Instance, nullptr, nullptr);
			else if (KeySize == 0x18 && UAbilitySystemComponent::InternalTryActivateAbilityOriginal2)
				bStarted = UAbilitySystemComponent::InternalTryActivateAbilityOriginal2(ASC, SpecHandle, PadHex18{}, &Instance, nullptr, nullptr);
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "Zipline exit: {} has{}; running{}; we started the jump: {}.", Rider.Pawn->GetName(), Known.empty() ? " no zipline abilities" : Known, Running.empty() ? " nothing" : Running,
				!bNeeded ? "not needed" : bStarted ? "yes" : "it refused");
	}

	inline void TickRider(UObject* Controller, UObject* Pawn, UObject* PlayerState)
	{
		static int StateOffset = Pawn->GetOffset("ZiplineState", false);
		constexpr int ReachedEndOffset = 0x1A;
		static FLogBudget Budget{ 40 };
		auto& Rider = Riders[Controller];
		auto Time = GetTickCount64();

		if (Rider.Pawn != Pawn || Rider.PawnIndex != Pawn->InternalIndex)
		{
			EndImmunity(Rider, "another body");
			Rider = { Pawn, Pawn->InternalIndex, PlayerState, PlayerState->InternalIndex };
		}

		if (StateOffset == -1)
			return;

		bool bRiding = Ascender26::IsRiding(Pawn);

		if (bRiding)
		{
			if (!Rider.bRiding)
			{
				EndImmunity(Rider, "on a zipline again");
				auto Zipline = Ascender26::GetActorIn(Pawn, "ZiplineState");
				Rider.Zipline = Zipline ? Zipline->GetName() : "a zipline";
			}

			Rider.bRiding = true;
			return;
		}

		if (Rider.bRiding)
		{
			Rider.bRiding = false;
			Rider.OffAt = Time;
			Rider.bImmune = SetImmune(PlayerState, true);
			Rider.bChecked = *((bool*)Pawn + StateOffset + ReachedEndOffset);

			if (Budget.Take())
				LOG_INFO(LogDev, "Zipline exit: {} got off {} ({}), no fall damage until they land: {}.", Pawn->GetName(), Rider.Zipline, Rider.bChecked ? "at the end" : "early", Rider.bImmune);
		}

		bool bFalling = SelfTest::GetMovementMode(Pawn) == 3 /* MOVE_Falling */;

		// Their own game gets a moment to start it first.
		if (!Rider.bChecked && Time - Rider.OffAt >= 250)
		{
			Rider.bChecked = true;
			auto ASC = (UAbilitySystemComponent*)SelfTest::GetObjectProp(PlayerState, "AbilitySystemComponent");

			if (ASC && bFalling)
				StartFloating(ASC, Rider);
		}

		if (Rider.bImmune && Time - Rider.OffAt >= 800 && !bFalling)
			EndImmunity(Rider, "landed");
		else if (Rider.bImmune && Time - Rider.OffAt >= 30000)
			EndImmunity(Rider, "too long");
	}

	template <typename T>
	inline void Tick(T* Driver)
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-nozipexit") != std::string::npos;
		static auto PawnClass = bOff ? nullptr : FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");

		if (!PawnClass)
			return;

		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? (UObject*)Connections.at(i)->GetPlayerController() : nullptr;
			auto Pawn = Controller ? SelfTest::GetObjectProp(Controller, "Pawn") : nullptr;
			auto PlayerState = Controller ? SelfTest::GetObjectProp(Controller, "PlayerState") : nullptr;

			if (Pawn && PlayerState && Pawn->IsA(PawnClass))
			{
				TickRider(Controller, Pawn, PlayerState);
				continue;
			}

			auto Known = Riders.find(Controller); // dead, or in a car

			if (Known != Riders.end())
			{
				EndImmunity(Known->second, "no body");
				Riders.erase(Known);
			}
		}
	}
}
