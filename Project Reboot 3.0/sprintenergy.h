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
#include <filesystem>
#include <format>
#include <fstream>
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

	// How the match gives energy back after a sprint. The player's game measures it there and keeps it for the next lobby (sprint-refill.txt
	// in %TEMP%\FishMP). Until then these are guesses: the match's stamina comes back at 6.25 a second.
	struct FRefill { float Delay = 1.f, Rate = 6.25f; bool bMeasured = false; };

	inline std::filesystem::path GetRefillFile()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		return std::filesystem::path(Temp) / L"FishMP" / std::format(L"sprint-refill-{:.2f}.txt", Fortnite_Version);
	}

	inline FRefill& GetRefill()
	{
		static FRefill Refill = [] {
			FRefill Result;
			std::ifstream In(GetRefillFile());

			if (float Delay = 0.f, Rate = 0.f; In >> Delay >> Rate && Delay >= 0.f && Delay <= 10.f && Rate >= 1.f && Rate <= 200.f)
				Result = { Delay, Rate, true };

			LOG_INFO(LogDev, "Sprint energy: comes back after {:.2f} s with {:.2f} a second ({}).", Result.Delay, Result.Rate, Result.bMeasured ? "measured in a match" : "a guess");
			return Result;
		}();
		return Refill;
	}

	struct FEnergy
	{
		int Index = -1;
		float Last = -1.f;
		bool bUsed = false; // since it was last full
		ULONGLONG LastTime = 0, StillSince = 0;
		ULONGLONG RiseAt = 0, StopAt = 0; // measuring
		float RiseFrom = 0.f;
	};

	inline float GetMaxEnergy(UObject* ASC)
	{
		int SetsOffset = ASC ? ASC->GetOffset("SpawnedAttributes", false) : -1;
		float Max = 0.f;

		if (SetsOffset <= 0)
			return Max;

		auto& Sets = ASC->Get<TArray<UObject*>>(SetsOffset);

		for (int i = 0; i < Sets.Num(); ++i)
		{
			int Offset = SelfTest::IsLive(Sets.at(i)) ? Sets.at(i)->GetOffset("MaxStamina", false) : -1;

			if (Offset > 0)
				Max = (std::max)(Max, ((float*)((uint8*)Sets.at(i) + Offset))[3]);
		}

		return Max;
	}

	// In FISH's match of 1 January (13:05) the player's game had 1 energy in the lobby where the server had 100, so the sprint ended the moment
	// it began, and nothing gave it back there. So the first time it's filled up, and after a sprint it comes back bit by bit like in the match
	// (jumping to full felt wrong, 2 January). The maximum is the character's MaxStamina. In the lobby only, on both sides.
	inline void FillEnergy(UObject* Energy, UObject* ASC, FEnergy& State, const char* Side)
	{
		static FLogBudget Budget{ 10 };
		int EnergyOffset = Energy->GetOffset("CurrentEnergy", false), UsingOffset = Energy->GetOffset("bIsUsingEnergy", false);
		auto Time = GetTickCount64();

		if (EnergyOffset <= 0)
			return;

		auto& Current = Energy->Get<float>(EnergyOffset);
		bool bUsing = UsingOffset > 0 && Energy->ReadBitfieldValue(UsingOffset, GetFieldMask(Energy->GetProperty("bIsUsingEnergy", false)));

		if (State.Index != Energy->InternalIndex)
			State = { Energy->InternalIndex, Current, false, Time, Time };

		float Seconds = (std::min)((Time - State.LastTime) / 1000.f, 1.5f), Max = GetMaxEnergy(ASC);
		State.LastTime = Time;
		State.bUsed = State.bUsed || bUsing;

		// The game changes it itself: leave it alone.
		if (bUsing || Current != State.Last || Max <= 1.f || Current >= Max)
		{
			State.Last = Current;
			State.StillSince = Time;
			return;
		}

		auto& Refill = GetRefill();
		float Before = Current;

		if (Time - State.StillSince < (ULONGLONG)(State.bUsed ? Refill.Delay * 1000.f : 1000.f))
			return;

		Current = State.bUsed ? (std::min)(Max, Current + Refill.Rate * Seconds) : Max;
		State.Last = Current; // StillSince stays, so it goes on with the next look
		SelfTest::Params("/Script/EnergyRuntime.FortComponent_Energy.OnCurrentEnergyAttributesChanged").Call(Energy);

		if ((!State.bUsed || Current >= Max) && Budget.Take())
			LOG_INFO(LogDev, "Sprint energy ({}): {} in the lobby, {:.2f} to {:.2f} of {:.0f}.", Side, State.bUsed ? "came back bit by bit" : "filled up once", Before, Current, Max);
	}

	// In the match, the player's game: when the energy comes back after a sprint, and how fast.
	inline void MeasureRefill(UObject* Energy, FEnergy& State)
	{
		static FLogBudget Budget{ 10 };
		int EnergyOffset = Energy->GetOffset("CurrentEnergy", false);
		auto Time = GetTickCount64();

		if (EnergyOffset <= 0)
			return;

		float Current = Energy->Get<float>(EnergyOffset);

		if (State.Index != Energy->InternalIndex)
			State = { Energy->InternalIndex, Current };

		if (Current < State.Last) // sprinting
		{
			State.StopAt = Time;
			State.RiseAt = 0;
		}
		else if (Current > State.Last && State.StopAt && !State.RiseAt)
		{
			State.RiseAt = Time;
			State.RiseFrom = Current;
		}
		else if (State.RiseAt && Time - State.RiseAt >= 1000 && Current > State.Last) // not when it was full before that
		{
			float Rate = (Current - State.RiseFrom) * 1000.f / (Time - State.RiseAt), Delay = (State.RiseAt - State.StopAt) / 1000.f;
			State.RiseAt = State.StopAt = 0;

			if (Rate >= 1.f && Rate <= 200.f && Delay <= 10.f && Budget.Take())
			{
				GetRefill() = { Delay, Rate, true };
				std::error_code Error;
				std::filesystem::create_directories(GetRefillFile().parent_path(), Error);
				std::ofstream(GetRefillFile()) << Delay << " " << Rate;
				LOG_INFO(LogDev, "Sprint energy: in the match it comes back after {:.2f} s with {:.2f} a second, kept for the lobby.", Delay, Rate);
			}
		}

		State.Last = Current;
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

#ifndef CLIENT_ONLY // the player's game does it in TickLocal, more often
		static std::map<UObject*, FEnergy> AllEnergy; // by controller, only compared

		if (Energy)
			FillEnergy(Energy, ASC, AllEnergy[Controller], Side);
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
		static UObject* Energy = nullptr;
		static FEnergy EnergyState;
		auto Controller = SelfTest::GetLocalPC();

		if (bOff || !SprintClass || !Controller)
			return;

		if (Time >= NextFind)
		{
			NextFind = Time + 1000;
			Phase = GetPhase();
			Component = Phase == 2 /* Warmup */ ? GetComponent(Controller, SprintClass) : nullptr;
			static auto EnergyClass = FindObject<UClass>(L"/Script/EnergyRuntime.FortComponent_Energy");
			Energy = nullptr;

			for (auto Name : { "Pawn", "PlayerState", "" })
			{
				auto Actor = *Name ? SelfTest::GetObjectProp(Controller, Name) : Controller;

				if (!Energy && Actor && EnergyClass)
					Energy = GetComponent(Actor, EnergyClass);
			}
		}

		if (SelfTest::IsLive(Energy))
		{
			if (Phase == 2)
			{
				auto OwnState = SelfTest::GetObjectProp(Controller, "PlayerState");
				FillEnergy(Energy, OwnState ? SelfTest::GetObjectProp(OwnState, "AbilitySystemComponent") : nullptr, EnergyState, "player's game");
			}
			else if (Phase > 2)
				MeasureRefill(Energy, EnergyState);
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
