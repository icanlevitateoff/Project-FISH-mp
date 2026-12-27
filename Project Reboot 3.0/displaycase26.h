#pragma once

// 22.40 and up: the holo chests that open with keys. Each one picks its weapon when the game mode says the loot tables are ready,
// which never happens on our server, so they took the key and gave nothing (FISH, 24 December). This makes them pick.

#include "reboot.h"
#include "bytecodedump26.h"
#include "FortGameStateAthena.h"
#include "FortLootPackage.h"
#include "FortPickup.h"
#include "GameplayStatics.h"
#include "KismetStringLibrary.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace DisplayCase26
{
	struct FCase
	{
		int Index = -1;
		int Tries = 0;
		ULONGLONG Opened = 0;
		bool bDone = false; // its loot is out
	};

	// The native parent of every kind of case. Which module it is in isn't known, so look for its name.
	inline UClass* FindCaseClass()
	{
		static UClass* Class = nullptr;
		static ULONGLONG Next = 0;
		static int Tries = 0;

		if (Class || Tries >= 6 || GetTickCount64() < Next)
			return Class;

		++Tries;
		Next = GetTickCount64() + 10000;
		auto Name = UKismetStringLibrary::Conv_StringToName(L"FortKeysAndLocksDisplayCase");
		static auto ClassClass = FindObject<UClass>(L"/Script/CoreUObject.Class");

		for (int i = 0; ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = ChunkedObjects->GetObjectByIndex(i);

			if (Object && Object->NamePrivate.ComparisonIndex.Value == Name.ComparisonIndex.Value && Object->ClassPrivate == ClassClass)
			{
				Class = (UClass*)Object;
				break;
			}
		}

		if (Class || Tries == 6)
			LOG_INFO(LogDev, "Holo chests: their class is {}.", Class ? Class->GetFullName() : "missing");

		return Class;
	}

	// Up to 25.30 there is no native class: the cases are blueprints of their own (04:40 match on 27 December, 25.30).
	inline std::vector<UClass*> FindCaseClasses()
	{
		static std::vector<UClass*> Classes;
		static ULONGLONG Next = 0;
		static int Tries = 0;

		if (Fortnite_Version >= 26)
		{
			auto Class = FindCaseClass();
			return Class ? std::vector<UClass*>{ Class } : std::vector<UClass*>{};
		}

		if (Tries >= 12 || GetTickCount64() < Next) // each kind is loaded with the piece of map it's in
			return Classes;

		++Tries;
		Next = GetTickCount64() + 15000;
		static const wchar_t* Folder = L"/KeysAndLocks/Items/KeysAndLocks/";

		for (auto Name : { L"BGA_KeysAndLocks_DisplayCase", L"BGA_KeysAndLocks_DisplayCase_Consumable", L"BGA_KeysAndLocks_DisplayCaseWild" })
		{
			auto Class = FindObject<UClass>((std::wstring(Folder) + Name + L"." + Name + L"_C").c_str());

			if (!Class || std::find(Classes.begin(), Classes.end(), Class) != Classes.end())
				continue;

			Classes.push_back(Class);
			LOG_INFO(LogDev, "Holo chests: found {}.", ((UObject*)Class)->GetName());
		}

		return Classes;
	}

	// All cases on the map. One kind can be a child of another, so each only once.
	inline std::vector<AActor*> GetCases()
	{
		std::vector<AActor*> Result;

		for (auto Class : FindCaseClasses())
		{
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Actors.Num(); ++i)
			{
				if (auto Actor = Actors.at(i); Actor && std::find(Result.begin(), Result.end(), Actor) == Result.end())
					Result.push_back(Actor);
			}

			Actors.Free();
		}

		return Result;
	}

	inline FName GetGroup(AActor* Case)
	{
		FName Group{};
		int Offset = Case->GetOffset("Tier Group Name", false);

		if (Offset != -1)
			Group.ComparisonIndex.Value = *(uint32*)((uint8*)Case + Offset); // names are 4 bytes in this exe

		return Group;
	}

	inline void Drop(UFortItemDefinition* Definition, int Count, int Ammo, const FVector& At)
	{
		PickupCreateData Data;
		Data.ItemEntry = FFortItemEntry::MakeItemEntry(Definition, Count, Ammo);
		Data.SpawnLocation = At;
		Data.bToss = true;
		Data.bRandomRotation = true;
		Data.SourceType = EFortPickupSourceTypeFlag::GetContainerValue();
		Data.bShouldFreeItemEntryWhenDeconstructed = true;
		auto Pickup = AFortPickup::SpawnPickup(Data);
		LOG_INFO(LogInteraction, "Holo chests: dropped {} x{}, pickup {}.", Definition->GetName(), Count, Pickup ? "spawned" : "FAILED");
	}

	// The case is open: make sure there is something to pick up.
	inline void CheckLoot(AActor* Case, TArray<FFortItemEntry>& Loot, const std::vector<FVector>& Players)
	{
		static auto PickupClass = FindObject<UClass>(L"/Script/FortniteGame.FortPickup");
		auto At = Case->GetActorLocation();
		std::vector<UFortItemDefinition*> Wanted;

		for (int i = 0; i < Loot.Num(); ++i)
		{
			if (auto Definition = Loot.AtPtr(i, FFortItemEntry::GetStructSize())->GetItemDefinition())
				Wanted.push_back(Definition);
		}

		auto Pickups = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PickupClass);
		bool bThere = false;

		for (int i = 0; i < Pickups.Num() && !bThere; ++i)
		{
			auto Pickup = (AFortPickup*)Pickups.at(i);

			if (!Pickup || std::find(Wanted.begin(), Wanted.end(), Pickup->GetPrimaryPickupItemEntry()->GetItemDefinition()) == Wanted.end())
				continue;

			auto Where = Pickup->GetActorLocation();
			bThere = std::abs(Where.X - At.X) < 500 && std::abs(Where.Y - At.Y) < 500 && std::abs(Where.Z - At.Z) < 500;
		}

		Pickups.Free();
		LOG_INFO(LogInteraction, "Holo chests: {} was opened, {} items inside, dropped by the game {}.", Case->GetName(), Wanted.size(), bThere);

		if (bThere)
			return;

		// In front of whoever opened it.
		auto Spot = At;
		double Best = 1e12;

		for (auto& Player : Players)
		{
			double X = Player.X - At.X, Y = Player.Y - At.Y, Length = std::sqrt(X * X + Y * Y);

			if (Length < Best && Length > 1)
			{
				Best = Length;
				Spot.X = At.X + X / Length * 100;
				Spot.Y = At.Y + Y / Length * 100;
			}
		}

		Spot.Z = At.Z + 60;

		if (!Wanted.empty())
		{
			for (int i = 0; i < Loot.Num(); ++i)
			{
				auto Entry = Loot.AtPtr(i, FFortItemEntry::GetStructSize());

				if (Entry->GetItemDefinition())
					Drop(Entry->GetItemDefinition(), Entry->GetCount(), Entry->GetLoadedAmmo(), Spot);
			}

			return;
		}

		// It never picked anything. A key should still be worth something.
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto Drops = PickLootDrops(UKismetStringLibrary::Conv_StringToName(L"Loot_AthenaTreasure"), GameState ? GameState->GetWorldLevel() : 0);

		for (auto& Item : Drops)
		{
			if (Item.ItemEntry && Item->GetItemDefinition())
				Drop(Item->GetItemDefinition(), Item->GetCount(), Item->GetLoadedAmmo(), Spot);
		}
	}

	// Twice a second, with a player in the lobby or the match.
	inline void Tick(const std::vector<FVector>& Players)
	{
		static std::unordered_map<AActor*, FCase> Cases;
		int Picked = 0;

		for (auto Actor : GetCases())
		{
			if (Actor->IsActorBeingDestroyed())
				continue;

			auto& Case = Cases[Actor];

			if (Case.Index != Actor->InternalIndex)
			{
				Case = {};
				Case.Index = Actor->InternalIndex;
			}

			if (Case.bDone)
				continue;

			struct FOffsets { int Item, Loot, Opened, Spawned, Manager; };
			static std::unordered_map<UObject*, FOffsets> AllOffsets; // the blueprints lay these out themselves
			auto [Found, bNew] = AllOffsets.try_emplace((UObject*)Actor->ClassPrivate);
			auto& Offsets = Found->second;

			if (bNew)
			{
				Offsets = { Actor->GetOffset("ItemDefinition", false), Actor->GetOffset("Loot", false), Actor->GetOffset("Opened", false),
					Actor->GetOffset("b_LootSpawned", false), Actor->GetOffset("Spawner", false) };
				LOG_INFO(LogDev, "Holo chests: {} picks from {}, fields at 0x{:x} 0x{:x} 0x{:x} 0x{:x} 0x{:x}.", Actor->ClassPrivate->GetName(),
					GetGroup(Actor).ComparisonIndex.Value ? GetGroup(Actor).ToString() : "nothing", Offsets.Item, Offsets.Loot, Offsets.Opened, Offsets.Spawned, Offsets.Manager);
				BytecodeDump26::DumpClass(Actor, Fortnite_Version < 26); // to read how those work, once per kind

				if (auto Manager = Fortnite_Version < 26 && Offsets.Manager != -1 ? Actor->Get<UObject*>(Offsets.Manager) : nullptr)
					BytecodeDump26::DumpClass(Manager, true);
			}

			if (Offsets.Item == -1 || Offsets.Loot == -1 || Offsets.Opened == -1 || Offsets.Spawned == -1 || Offsets.Manager == -1)
				continue;

			auto& Loot = Actor->Get<TArray<FFortItemEntry>>(Offsets.Loot);

			if (Actor->Get<bool>(Offsets.Opened))
			{
				if (!Case.Opened)
					Case.Opened = GetTickCount64();

				// The loot comes with the opening animation.
				if (!Actor->Get<bool>(Offsets.Spawned) && GetTickCount64() - Case.Opened < 5000)
					continue;

				Case.bDone = true;
				CheckLoot(Actor, Loot, Players);
				continue;
			}

			// The case's own event for picking. It needs its manager, so that no two cases hold the same weapon.
			if (Case.Tries >= 3 || Picked >= 2 || Loot.Num() > 0 && Actor->Get<UObject*>(Offsets.Item) || !Actor->Get<UObject*>(Offsets.Manager))
				continue;

			auto ChooseFn = Actor->FindFunction("ChooseAndInitializeItemDefinition");
			++Case.Tries;
			++Picked;

			if (!ChooseFn || ChooseFn->GetPropertiesSize() > 0x100)
			{
				LOG_WARN(LogDev, "Holo chests: {} can't be made to pick.", Actor->GetName());
				Case.Tries = 3;
				continue;
			}

			alignas(16) uint8 Parameters[0x100]{};
			Actor->ProcessEvent(ChooseFn, Parameters);
			Actor->ForceNetUpdate();

			auto Item = Actor->Get<UObject*>(Offsets.Item);
			LOG_INFO(LogDev, "Holo chests: {} picked {} ({} items, try {}).", Actor->GetName(), Item ? Item->GetName() : "nothing", Loot.Num(), Case.Tries);
		}
	}
}
