#pragma once

// 26.x: vending machines. Like the upgrade benches they work through a conversation menu whose server half was left out of this
// exe. So each machine holds a few items of its kind and shows them in our own copy of that menu (conversation26.h). They are free
// since players have no gold yet.

#include "reboot.h"
#include "conversation26.h"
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
		int Serial = 0;
		std::vector<std::vector<LootDrop>> Items; // each with its ammo; empty once it's sold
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

	inline void Free(std::vector<LootDrop>& Drops)
	{
		for (auto& Drop : Drops)
		{
			PickupCreateData Data; // frees the entry when it goes away
			Data.ItemEntry = Drop.ItemEntry;
			Data.bShouldFreeItemEntryWhenDeconstructed = Drop.ItemEntry != nullptr;
		}

		Drops.clear();
	}

	inline bool IsAmmo(LootDrop& Drop)
	{
		return Lower(((UObject*)Drop->GetItemDefinition())->GetPathName()).find("ammo") != std::string::npos;
	}

	// One roll of the chest loot that has an item of this kind, preferably a rare or better one. The ammo comes along with it.
	inline std::vector<LootDrop> Pick(const std::vector<std::string>& Kind, int WorldLevel)
	{
		auto Group = UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaTreasure");
		std::vector<LootDrop> Best;
		int BestScore = 0;

		static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");

		// Is it what this machine sells?
		auto Fits = [&](LootDrop& Drop) {
			auto Definition = Drop.ItemEntry ? (UObject*)Drop->GetItemDefinition() : nullptr;

			if (!Definition || IsAmmo(Drop))
				return false;

			if (Kind.empty())
				return WeaponClass && Definition->IsA(WeaponClass);

			auto Path = Lower(Definition->GetPathName());
			return std::any_of(Kind.begin(), Kind.end(), [&](auto& Part) { return Path.find(Part) != std::string::npos; });
		};

		for (int i = 0; i < 60 && BestScore < 2; ++i)
		{
			auto Drops = PickLootDrops(Group, WorldLevel);
			int Score = 0;

			for (auto& Drop : Drops)
			{
				if (!Fits(Drop))
					continue;

				auto Definition = (UObject*)Drop->GetItemDefinition();
				auto Name = Definition->GetName();
				bool bWeapon = WeaponClass && Definition->IsA(WeaponClass);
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

		// Not the rest of the chest.
		std::vector<LootDrop> Kept, Rest;

		for (auto& Drop : Best)
			(Drop.ItemEntry && Drop->GetItemDefinition() && (Fits(Drop) || IsAmmo(Drop)) ? Kept : Rest).push_back(Drop);

		std::stable_partition(Kept.begin(), Kept.end(), [](auto& Drop) { return !IsAmmo(Drop); }); // the name comes from the first
		Free(Rest);
		return Kept;
	}

	// The name players see, with its rarity.
	inline std::wstring GetTitle(UObject* Definition)
	{
		std::string Name;

		for (auto Property : { "ItemName", "DisplayName" })
		{
			int Offset = Definition->GetOffset(Property, false);

			if (Offset != -1 && Name.empty())
				Name = UKismetTextLibrary::Conv_TextToString(Definition->Get<FText>(Offset)).ToString();
		}

		auto Id = Definition->GetName();

		if (Name.empty())
			Name = Id;

		static constexpr const char* Rarities[][2] = { { "_UC", "Uncommon " }, { "_VR", "Epic " }, { "_SR", "Legendary " }, { "_R", "Rare " }, { "_C", "Common " } };

		for (auto& [Ending, Rarity] : Rarities)
		{
			if (Id.ends_with(Ending))
			{
				Name = Rarity + Name;
				break;
			}
		}

		return std::wstring(Name.begin(), Name.end());
	}

	inline FMachine& GetMachine(AActor* Machine)
	{
		static std::unordered_map<AActor*, FMachine> Machines;
		auto& State = Machines[Machine];

		if (State.Index == Machine->InternalIndex && (!State.Serial || State.Serial == Vehicles26::GetSerial(Machine)))
			return State;

		State = {};
		State.Index = Machine->InternalIndex;
		State.Serial = Vehicles26::GetSerial(Machine);

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto Kind = GetKind(Lower(((UObject*)Machine->ClassPrivate)->GetName()));

		for (int i = 0; Globals::bFillVendingMachines && i < Stock; ++i)
		{
			std::vector<LootDrop> Drops;

			for (int Try = 0; Try < 3; ++Try) // something else than it has already
			{
				Free(Drops);
				Drops = Pick(Kind, GameState ? GameState->GetWorldLevel() : 0);

				if (Drops.empty() || std::none_of(State.Items.begin(), State.Items.end(), [&](auto& Other) { return Other[0]->GetItemDefinition() == Drops[0]->GetItemDefinition(); }))
					break;
			}

			for (auto& Drop : Drops)
				((UObject*)Drop->GetItemDefinition())->AddToRoot(); // so it's still loaded when somebody buys it

			if (!Drops.empty())
				State.Items.push_back(Drops);
		}

		return State;
	}

	inline void Give(AFortPlayerControllerAthena* Controller, AActor* Machine, size_t Which)
	{
		auto& State = GetMachine(Machine);
		auto Pawn = Controller->GetMyFortPawn();

		if (Which >= State.Items.size())
			return;

		auto Drops = State.Items[Which];
		State.Items[Which].clear();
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

		LOG_INFO(LogInteraction, "Vending machine: {} gave{}.", ((UObject*)Machine->ClassPrivate)->GetName(), Names.empty() ? " nothing, that was sold" : Names);
	}

	// The nodes are those of the weapon machines' own conversation (NPCLibrary_Conversation_VendingMachine_Weapons).
	inline bool ShowMenu(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		static const Conversation26::FNode Nodes[Stock] = { { 0x41f81249ad964101, 0xaa55fe842d0ae387 }, { 0x42cf9172d210b10f, 0x883a5fb9e31c098a }, { 0x4a1c3e0b58f8f1c5, 0x9533273cd7892380 } };
		auto& State = GetMachine(Machine);
		std::vector<Conversation26::FOption> Options;

		for (size_t i = 0; i < State.Items.size(); ++i)
		{
			if (State.Items[i].empty())
				continue;

			Options.push_back({ L"BUY " + GetTitle((UObject*)State.Items[i][0]->GetItemDefinition()), L"Conversation.Choice.Category.Service", Nodes[i],
				[Machine, i](AFortPlayerControllerAthena* Buyer) { Give(Buyer, Machine, i); }, ((UObject*)State.Items[i][0]->GetItemDefinition())->GetPathName() });
		}

		bool bMedical = Lower(((UObject*)Machine->ClassPrivate)->GetName()).find("mending") != std::string::npos;
		std::wstring Text = Options.empty() ? L"Sold out!" : L"What would you like?";
		Options.push_back({ L"BACK", L"Conversation.Choice.Category.Back", { 0x4b5d3402e53b7f7c, 0x7eec98a3ecbb8880 }, nullptr });
		return Conversation26::Show(Controller, Machine, bMedical ? L"MENDING MACHINE" : L"WEAPON-O-MATIC", Text, { 0x4368212913bf976a, 0xd3bb573b0b608ca5 }, Options);
	}

	// True if this was a vending machine or a bounty board.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Machine)
	{
		auto Name = HasLateFixes() || Fortnite_Version >= 26 ? ((UObject*)Machine->ClassPrivate)->GetName() : std::string();

		if (Name.find("StationProp_JobBoard") != std::string::npos)
		{
			Menu26::Dump(Machine, "JobBoard"); // to build its menu from
			return false;
		}

		if (Name.find("StationProp_VendingMachine") == std::string::npos)
			return false;

		auto& State = GetMachine(Machine);

		if (GetTickCount64() - State.LastUse < 700) // one press can arrive more than once
			return true;

		State.LastUse = GetTickCount64();

		// Pressed again and never got an answer from a menu: it isn't there.
		bool bNoMenu = Conversation26::Find(Controller) && !Conversation26::bWorks;

		if (bNoMenu)
			Conversation26::Close(Controller, "it doesn't seem to show");

		if (bNoMenu || !ShowMenu(Controller, Machine))
		{
			for (size_t i = 0; i < State.Items.size(); ++i)
			{
				if (!State.Items[i].empty())
				{
					Give(Controller, Machine, i);
					break;
				}
			}
		}

		return true;
	}
}
