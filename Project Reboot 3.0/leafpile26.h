#pragma once

// 26.30: hiding in a leaf pile keeps the player from aiming (GA_Athena_Bush_AimBlocker). In the match of 31 December FISH's truck ended in a
// pile, the blocker and the pile's effects stayed on until death 28 seconds later, and pickaxe swings were rejected. That the blocker did
// that is likely, not proven. So once the player touches no pile or bush any more for two seconds, end what the pile left behind.
// Log lines start with "Leaf pile:"; -noleafpile turns it off.

#include "reboot.h"
#include "fishbots.h"
#include "hidingprop26.h"
#include "selftest.h"
#include "slowheal28.h"
#include <format>
#include <map>
#include <string>

namespace LeafPile26
{
	struct FState
	{
		int PawnIndex = -1;
		ULONGLONG OutSince = 0;
		std::string Logged;
	};

	// What the player stands in: names of the things with leaves, and the number of all.
	inline std::string GetTouched(UObject* Pawn, int& All)
	{
		static auto ActorClass = FindObject<UClass>(L"/Script/Engine.Actor");
		SelfTest::Params Get("/Script/Engine.Actor.GetOverlappingActors");
		int Offset = Get.Fn ? FindOffsetStruct(Get.Path, "OverlappingActors", false) : -1;
		std::string Names;
		All = -1;

		if (Offset == -1 || !Get.Set<UClass*>("ClassFilter", ActorClass).Call(Pawn))
			return Names;

		auto& Actors = *(TArray<UObject*>*)(Get.Data.data() + Offset);
		All = Actors.Num();

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Name = Actors.at(i) ? ((UObject*)Actors.at(i)->ClassPrivate)->GetName() : "";

			for (auto Part : { "Leaf", "Leaves", "Bush", "Grass", "Hay", "Foliage", "Corn", "Hiding" })
			{
				if (Name.find(Part) != std::string::npos)
				{
					Names += " " + Name;
					break;
				}
			}
		}

		Actors.FreeEngine();
		return Names;
	}

	// Every half second for each player.
	inline void Look(UObject* ASC, UObject* Pawn)
	{
		static bool bOff = !RvaOnBuild(26.30, 1) || std::string(GetCommandLineA()).find("-noleafpile") != std::string::npos;
		static std::map<UObject*, FState> States; // by ability system, only compared
		static FLogBudget Budget{ 12 };

		if (bOff)
			return;

		auto Blockers = HidingProp26::GetRunning(ASC, "Bush_AimBlocker");
		auto& State = States[ASC];

		if (Blockers.empty() || State.PawnIndex != Pawn->InternalIndex)
		{
			State = { Pawn->InternalIndex, 0, "" };

			if (Blockers.empty())
				return;
		}

		int All = -1;
		auto Touched = GetTouched(Pawn, All);

		if (Touched != State.Logged || State.Logged.empty() && !State.OutSince)
		{
			State.Logged = Touched;

			if (Budget.Take())
				LOG_INFO(LogDev, "Leaf pile: {} can't aim ({}), touches {} things, leaves:{}.", Pawn->GetName(), Blockers[0].Name, All, Touched.empty() ? " none" : Touched);
		}

		if (!Touched.empty() || All == -1)
		{
			State.OutSince = 0;
			return;
		}

		auto Time = GetTickCount64();

		if (!State.OutSince)
			State.OutSince = Time;

		if (Time - State.OutSince < 2000)
			return;

		State.OutSince = Time;
		std::string Removed, Kept;

		for (auto& Effect : SlowHeal28::GetEffects(ASC))
		{
			if (Effect.Text.find("LeafPile") != std::string::npos)
			{
				SlowHeal28::RemoveEffect(ASC, Effect.Definition);
				Removed += " " + Effect.Text;
			}
			else if (Effect.Text.find("StealthGrass") != std::string::npos)
				Kept += " " + Effect.Text;
		}

		// Real tall grass hides without a pile, and has the same blocker.
		bool bGrassOnly = Removed.empty() && !Kept.empty();

		if (!bGrassOnly)
		{
			for (auto& Blocker : Blockers)
			{
				for (auto Instance : Blocker.Instances)
					SelfTest::Params("/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility").Call(Instance);
			}
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "Leaf pile: {} left it. Aim blocker {}, took away{}, kept{}.", Pawn->GetName(), bGrassOnly ? "left alone" : "cancelled", Removed.empty() ? " nothing" : Removed, Kept.empty() ? " nothing" : Kept);
	}
}
