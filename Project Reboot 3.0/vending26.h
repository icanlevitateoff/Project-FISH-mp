#pragma once

// 26.x: vending machines. Like the upgrade benches they work through a conversation menu whose server half was left out of this
// exe. So each machine holds a few items of its kind, and using it throws out the next one, for free since players have no gold.

#include "reboot.h"
#include "menu26.h"
#include "FortGameStateAthena.h"
#include "FortLootPackage.h"
#include "FortPickup.h"
#include "FortPlayerControllerAthena.h"
#include "KismetStringLibrary.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace Vending26
{
	constexpr int Stock = 3; // items in a machine

	struct FMachine
	{
		int Index = -1;
		int Sold = 0;
		ULONGLONG LastUse = 0;
	};

	inline std::string Lower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(), [](unsigned char C) { return (char)std::tolower(C); });
		return Text;
	}

	// What the machine sells, from its name (BP_StationProp_VendingMachine_E_Sniper_C): parts of the names of its items. Empty
	// means any weapon.
	inline std::vector<std::string> GetKind(const std::string& Machine)
	{
		if (Machine.find("mending") != std::string::npos || Machine.find("medic") != std::string::npos || Machine.find("heal") != std::string::npos)
			return { "shield", "medkit", "bandage", "mist", "mending", "medicine" };

		for (auto Kind : { "sniper", "smg", "dmr", "assault", "shotgun", "pistol" })
		{
			if (Machine.find(Kind) != std::string::npos)
				return { Kind };
		}

		return {};
	}

	// One roll of the chest loot that has an item of this kind, preferably a rare or better one. The ammo comes along with it.
	inline std::vector<LootDrop> Pick(const std::vector<std::string>& Kind, int WorldLevel)
	{
		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
		auto Group = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaTreasure");
		std::vector<LootDrop> Best;
		int BestScore = 0;

		auto Free = [](std::vector<LootDrop>& Drops) {
			for (auto& Drop : Drops)
			{
				PickupCreateData Data; // frees the entry when it goes away
				Data.ItemEntry = Drop.ItemEntry;
				Data.bShouldFreeItemEntryWhenDeconstructed = Drop.ItemEntry != nullptr;
			}

			Drops.clear();
		};

		for (int i = 0; i < 60 && BestScore < 2; ++i)
		{
			auto Drops = PickLootDrops(Group, WorldLevel);
			int Score = 0;

			for (auto& Drop : Drops)
			{
				auto Definition = Drop.ItemEntry ? (UObject*)Drop->GetItemDefinition() : nullptr;

				if (!Definition)
					continue;

				auto Name = Definition->GetName();
				auto Path = Lower(Definition->GetPathName());
				bool bWeapon = WeaponClass && Definition->IsA(WeaponClass);
				bool bFits = Kind.empty() ? bWeapon : std::any_of(Kind.begin(), Kind.end(), [&](auto& Part) { return Path.find(Part) != std::string::npos; });

				if (bFits && Path.find("ammo") == std::string::npos)
					Score = (std::max)(Score, !bWeapon || Name.ends_with("_R") || Name.ends_with("_VR") || Name.ends_with("_SR") ? 2 : 1);
			}

			if (Score > BestScore)
			{
				Free(Best);
				Best = Drops;
				BestScore = Score;
			}
			else
				Free(Drops);
		}

		return Best;
	}

	// True if this was a vending machine.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		auto Name = Fortnite_Version >= 26 ? ((UObject*)Machine->ClassPrivate)->GetName() : std::string();

		if (Name.find("StationProp_VendingMachine") == std::string::npos)
			return false;

		static std::unordered_map<AActor*, FMachine> Machines;
		auto& State = Machines[Machine];

		if (State.Index != Machine->InternalIndex)
		{
			State = {};
			State.Index = Machine->InternalIndex;
		}

		if (GetTickCount64() - State.LastUse < 1000) // one press can arrive more than once
			return true;

		State.LastUse = GetTickCount64();
		Menu26::Dump(Machine, "VendingMachine");

		if (!Globals::bFillVendingMachines || State.Sold >= Stock)
		{
			LOG_INFO(LogInteraction, "Vending machine: {} is empty.", Name);
			return true;
		}

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto Drops = Pick(GetKind(Lower(Name)), GameState ? GameState->GetWorldLevel() : 0);
		auto Pawn = Controller->GetMyFortPawn();
		auto At = Machine->GetActorLocation();

		if (Pawn) // out of the front, towards whoever used it
		{
			auto Player = Pawn->GetActorLocation();
			double X = Player.X - At.X, Y = Player.Y - At.Y, Length = std::sqrt(X * X + Y * Y);

			if (Length > 1)
			{
				At.X += X / Length * 90;
				At.Y += Y / Length * 90;
			}

			At.Z = Player.Z + 30;
		}

		std::string Names;

		for (auto& Drop : Drops)
		{
			if (!Drop.ItemEntry || !Drop->GetItemDefinition())
				continue;

			PickupCreateData Data;
			Data.ItemEntry = Drop.ItemEntry;
			Data.SpawnLocation = At;
			Data.bToss = true;
			Data.bRandomRotation = true;
			Data.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
			Data.bShouldFreeItemEntryWhenDeconstructed = true;
			Names += " " + ((UObject*)Drop->GetItemDefinition())->GetName();
			AFortPickup::SpawnPickup(Data);
		}

		if (!Names.empty())
			++State.Sold;

		LOG_INFO(LogInteraction, "Vending machine: {} gave{} ({} of {}).", Name, Names.empty() ? " nothing, no loot of its kind" : Names, State.Sold, Stock);
		return true;
	}
}
