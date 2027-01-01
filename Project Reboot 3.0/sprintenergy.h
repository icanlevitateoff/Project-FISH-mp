#pragma once

// 20.00 and up: tactical sprint in the lobby. Filling in the character's stamina (lobbystamina.h) didn't help on 26.30: it was full already,
// and still the bar was empty and the player's game never even tried to sprint (FISH, 31 December). The bar belongs to a component of its
// own (FortComponent_Energy), which needs its set of numbers, and the player's controller has a switch for tactical sprint. This writes down
// both in the lobby and in the match, on the server and in the player's game, and in the lobby it fills in what is missing.
// Log lines start with "Sprint energy"; -nosprintenergy turns it off.

#include "reboot.h"
#include "log.h"
#include "selftest.h"
#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <vector>

namespace SprintEnergy
{
	struct FSeen
	{
		int PawnIndex = -1, Phase = -1, Looks = 0;
		ULONGLONG Since = 0;
	};

	inline UObject* GetComponent(UObject* Actor, UClass* Class)
	{
		SelfTest::Params Get("/Script/Engine.Actor.GetComponentByClass");
		auto Component = Actor && Class && Get.Set<UClass*>("ComponentClass", Class).Call(Actor) ? Get.Get<UObject*>("ReturnValue", nullptr) : nullptr;
		return SelfTest::IsLive(Component) ? Component : nullptr;
	}

	// The object's own values, without those of the engine's classes.
	inline std::string Describe(UObject* Object)
	{
		if (!Object)
			return "none";

		std::string Text = Object->GetName() + ":";

		for (auto Class = (UClass*)Object->ClassPrivate; Class; Class = (UClass*)Class->GetSuperStruct())
		{
			auto ClassName = Class->GetName();

			if (ClassName == "ActorComponent" || ClassName == "AttributeSet" || ClassName == "Object")
				break;

			for (auto Field = *(void**)(__int64(Class) + Offsets::Children); Field && Text.size() < 1500; Field = GetNext(Field))
			{
				auto KindClass = *(FName**)(__int64(Field) + 8);
				auto Kind = KindClass ? KindClass->ToString() : "";
				int Offset = *(int*)(__int64(Field) + Offsets::Offset_Internal);
				auto Name = GetFNameOfProp(Field)->ToString();

				if (Offset <= 0)
					continue;

				auto At = (uint8*)Object + Offset;

				if (Kind == "BoolProperty")
					Text += std::format(" {}={}", Name, Object->ReadBitfieldValue(Offset, GetFieldMask(Field)));
				else if (Kind == "FloatProperty")
					Text += std::format(" {}={:.2f}", Name, *(float*)At);
				else if (Kind == "ObjectProperty")
				{
					auto Value = *(UObject**)At;
					Text += std::format(" {}={}", Name, !Value ? "none" : SelfTest::IsLive(Value) ? Value->GetName() : "?");
				}
				else if (Kind == "StructProperty" && Object->ClassPrivate->GetName().find("Set") != std::string::npos) // a number of an attribute set
					Text += std::format(" {}={:.2f}/{:.2f}", Name, ((float*)At)[2], ((float*)At)[3]);
			}
		}

		return Text;
	}

	struct FAbility { std::string Name; int Handle = -1; int Running = 0; };

	// Everything with "TacticalSprint" in its name that the player was given.
	inline std::vector<FAbility> GetAbilities(UObject* ASC)
	{
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);
		static int ActiveOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		std::vector<FAbility> Result;
		int ContainerOffset = ASC ? ASC->GetOffset("ActivatableAbilities", false) : -1;

		if (ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || HandleOffset == -1 || ActiveOffset == -1)
			return Result;

		auto& Items = *(TArray<uint8>*)((uint8*)ASC + ContainerOffset + ItemsOffset);

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Spec = (uint8*)Items.Data + (size_t)i * SpecStruct->GetPropertiesSize();
			auto Ability = *(UObject**)(Spec + AbilityOffset);

			if (Ability && Ability->GetName().find("TacticalSprint") != std::string::npos)
				Result.push_back({ Ability->GetName(), *(int*)(Spec + HandleOffset), Spec[ActiveOffset] });
		}

		return Result;
	}

	inline std::string DescribeAbilities(UObject* ASC)
	{
		std::string Text;

		for (auto& Ability : GetAbilities(ASC))
			Text += std::format(" {} (handle {}{})", Ability.Name, Ability.Handle, Ability.Running ? ", running" : "");

		return Text.empty() ? "none" : Text;
	}

	// The set of numbers among those of the ability system that fits.
	inline UObject* FindSet(UObject* ASC)
	{
		int Offset = ASC ? ASC->GetOffset("SpawnedAttributes", false) : -1;

		if (Offset == -1)
			return nullptr;

		auto& Sets = ASC->Get<TArray<UObject*>>(Offset);

		for (int i = 0; i < Sets.Num(); ++i)
		{
			if (SelfTest::IsLive(Sets.at(i)) && ((UObject*)Sets.at(i)->ClassPrivate)->GetName().find("Energy") != std::string::npos)
				return Sets.at(i);
		}

		return nullptr;
	}

	// In FISH's match of 1 January (13:05) the player's game had 1 energy in the lobby where the server had 100, and went on with 100 after the
	// bus. So the sprint ended the moment it began. The maximum is the character's MaxStamina. Player's game only.
	inline void FillEnergy(UObject* Energy, UObject* ASC)
	{
		static FLogBudget Budget{ 10 };
		static float Last = -1.f;
		int EnergyOffset = Energy->GetOffset("CurrentEnergy", false), SetsOffset = ASC ? ASC->GetOffset("SpawnedAttributes", false) : -1;
		int UsingOffset = Energy->GetOffset("bIsUsingEnergy", false);

		if (EnergyOffset <= 0 || SetsOffset <= 0 || UsingOffset > 0 && Energy->ReadBitfieldValue(UsingOffset, GetFieldMask(Energy->GetProperty("bIsUsingEnergy", false))))
			return;

		float Max = 0.f;
		auto& Sets = ASC->Get<TArray<UObject*>>(SetsOffset);

		for (int i = 0; i < Sets.Num(); ++i)
		{
			int Offset = SelfTest::IsLive(Sets.at(i)) ? Sets.at(i)->GetOffset("MaxStamina", false) : -1;

			if (Offset > 0)
				Max = (std::max)(Max, ((float*)((uint8*)Sets.at(i) + Offset))[3]);
		}

		auto& Current = Energy->Get<float>(EnergyOffset);
		float Before = Current;

		// Refills by itself otherwise, so only when it stood still since the last look.
		if (Max > 1.f && Current < Max && Current == Last)
		{
			Current = Max;
			SelfTest::Params("/Script/EnergyRuntime.FortComponent_Energy.OnCurrentEnergyAttributesChanged").Call(Energy);

			if (Budget.Take())
				LOG_INFO(LogDev, "Sprint energy (player's game): stood still at {:.2f} in the lobby, set to {:.0f}; right after: {:.2f}.", Before, Max, Current);
		}

		Last = Current;
	}

	// Once a second for each player. True if something was changed.
	inline bool Tick(UObject* Controller, UObject* Pawn, UObject* State, UObject* ASC, int Phase, const char* Side)
	{
		static bool bOff = Fortnite_Version < 20.f || std::string(GetCommandLineA()).find("-nosprintenergy") != std::string::npos;
		static auto EnergyClass = bOff ? nullptr : FindObject<UClass>(L"/Script/EnergyRuntime.FortComponent_Energy");
		static auto SprintClass = bOff ? nullptr : FindObject<UClass>(L"/Script/TacticalSprintRuntime.FortPlayerControllerComponent_TacticalSprint");
		static std::map<UObject*, FSeen> AllSeen; // by controller, only compared
		static FLogBudget Budget{ 12 }, FixBudget{ 12 };

		if (bOff || !Controller || !Pawn || (!EnergyClass && !SprintClass))
			return false;

		auto Time = GetTickCount64();
		auto& Seen = AllSeen[Controller];

		if (Seen.PawnIndex != Pawn->InternalIndex || Seen.Phase != Phase)
			Seen = { Pawn->InternalIndex, Phase, 0, Time };

		// The character needs a moment to be set up; then once more, to see what came later.
		if (Time - Seen.Since < 3000)
			return false;

		UObject* Energy = nullptr;
		UObject* Owner = nullptr;

		for (auto Actor : { Pawn, State, Controller })
		{
			if (!Energy && (Energy = GetComponent(Actor, EnergyClass)))
				Owner = Actor;
		}

		auto Sprint = GetComponent(Controller, SprintClass);
		int SetOffset = Energy ? Energy->GetOffset("EnergyComponentAttrSet", false) : -1;
		auto Set = SetOffset > 0 ? Energy->Get<UObject*>(SetOffset) : nullptr;

		if ((Seen.Looks == 0 || Seen.Looks == 1 && Time - Seen.Since > 12000) && Budget.Take())
		{
			++Seen.Looks;
			auto Known = FindSet(ASC);
			LOG_INFO(LogDev, "Sprint energy ({}): phase {}, {}, component on {}: {}", Side, Phase, Pawn->GetName(), Owner ? Owner->GetName() : "nobody", Describe(Energy));
			LOG_INFO(LogDev, "Sprint energy ({}): its numbers: {}; the ability system's: {}", Side, Describe(SelfTest::IsLive(Set) ? Set : nullptr), Known == Set ? "the same" : Describe(Known));
			LOG_INFO(LogDev, "Sprint energy ({}): switch: {}", Side, Describe(Sprint));
			LOG_INFO(LogDev, "Sprint energy ({}): abilities: {}", Side, DescribeAbilities(ASC));
		}

		if (Phase != 2 /* Warmup */)
			return false;

		bool bChanged = false;

#ifdef CLIENT_ONLY
		if (Energy)
			FillEnergy(Energy, ASC);
#endif

		if (SetOffset > 0 && !Set)
		{
			if (auto Known = FindSet(ASC))
			{
				Energy->Get<UObject*>(SetOffset) = Known;
				SelfTest::Params("/Script/EnergyRuntime.FortComponent_Energy.OnRep_EnergyAttrSet").Call(Energy);
				bChanged = true;

				if (FixBudget.Take())
					LOG_INFO(LogDev, "Sprint energy ({}): the component had no numbers, gave it {}.", Side, Known->GetName());
			}
		}

		static int EnabledOffset = -2;

		if (Sprint && EnabledOffset == -2)
			EnabledOffset = Sprint->GetOffset("bTacticalSprintEnabled", false);

		if (Sprint && EnabledOffset > 0)
		{
			static auto Mask = GetFieldMask(Sprint->GetProperty("bTacticalSprintEnabled", false));

			if (!Sprint->ReadBitfieldValue(EnabledOffset, Mask))
			{
				Sprint->SetBitfieldValue(EnabledOffset, Mask, true);
				bChanged = true;

				if (FixBudget.Take())
					LOG_INFO(LogDev, "Sprint energy ({}): tactical sprint was switched off in the lobby, now on.", Side);
			}
		}

		return bChanged;
	}

#ifdef CLIENT_ONLY
	// The player's game, in the lobby: when the sprint key is held and the game doesn't start the sprint by itself, start it, and write down
	// what happened. Once for each press.
	inline void TickLocal(int (*GetPhase)())
	{
		static ULONGLONG Next = 0, WantsSince = 0;
		static bool bTried = false, bLastWants = false;
		static FLogBudget Budget{ 20 };
		auto Time = GetTickCount64();

		if (Fortnite_Version < 20.f || Time < Next)
			return;

		Next = Time + 50;
		static auto SprintClass = FindObject<UClass>(L"/Script/TacticalSprintRuntime.FortPlayerControllerComponent_TacticalSprint");
		static bool bOff = std::string(GetCommandLineA()).find("-nosprintenergy") != std::string::npos;
		static UObject* Component = nullptr;
		static ULONGLONG NextFind = 0;
		static int Phase = -1;
		auto Controller = SelfTest::GetLocalPC();

		if (bOff || !SprintClass || !Controller)
			return;

		if (Time >= NextFind)
		{
			NextFind = Time + 1000;
			Phase = GetPhase();
			Component = Phase == 2 /* Warmup */ ? GetComponent(Controller, SprintClass) : nullptr;
		}

		if (Phase != 2 || !SelfTest::IsLive(Component))
			return;

		static int WantsOffset = Component->GetOffset("bWantsToTacticalSprint", false);
		static auto Mask = GetFieldMask(Component->GetProperty("bWantsToTacticalSprint", false));

		if (WantsOffset <= 0)
			return;

		bool bWants = Component->ReadBitfieldValue(WantsOffset, Mask);

		if (bWants != bLastWants)
		{
			bLastWants = bWants;
			WantsSince = Time;
			bTried = false;

			if (Budget.Take())
				LOG_INFO(LogDev, "Sprint energy (key): the game {} to sprint.", bWants ? "wants" : "no longer wants");
		}

		if (!bWants || bTried || Time - WantsSince < 300)
			return;

		bTried = true;
		auto State = SelfTest::GetObjectProp(Controller, "PlayerState");
		auto ASC = State ? SelfTest::GetObjectProp(State, "AbilitySystemComponent") : nullptr;

		for (auto& Ability : GetAbilities(ASC))
		{
			if (Ability.Name.find("GA_Athena_TacticalSprint_C") == std::string::npos)
				continue;

			bool bStarted = !Ability.Running && SelfTest::Params("/Script/GameplayAbilities.AbilitySystemComponent.TryActivateAbility")
				.Set<int>("AbilityToActivate", Ability.Handle).Set<bool>("bAllowRemoteActivation", true).Call(ASC);

			if (Budget.Take())
				LOG_INFO(LogDev, "Sprint energy (key): {} (handle {}) {}; now: {}", Ability.Name, Ability.Handle, Ability.Running ? "runs already" : bStarted ? "asked to start" : "couldn't be asked", DescribeAbilities(ASC));

			return;
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "Sprint energy (key): this game has no tactical sprint to start: {}", DescribeAbilities(ASC));
	}
#endif
}
