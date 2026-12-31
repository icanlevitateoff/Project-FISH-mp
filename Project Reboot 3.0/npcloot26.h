#pragma once

// 26.30: loot of animals, llamas, henchmen and characters. The AI spawner gives each of them an inventory, but the function that
// makes one is empty in this exe ("Can't create/initialize inventory on AI" in the engine's log), so they had no weapons and left
// nothing. Make the inventory just before the game asks for it. If nothing lies there shortly after a death, drop the loot
// ourselves: what they carried, and what the game's loot tables have for them. (-nonpcloot turns this off.)

#include "reboot.h"
#include "animals26.h"
#include "bosses28.h"
#include "bytecodedump26.h"
#include "DataTable.h"
#include "finder.h"
#include "fishbots.h"
#include "FortInventory.h"
#include "FortLootPackage.h"
#include "FortPickup.h"
#include "hooking.h"
#include "livingworld26.h"
#include "npcs26.h"
#include "selftest.h"
#include "vehicles26.h"
#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <vector>

namespace NpcLoot26
{
	struct FItem
	{
		UFortItemDefinition* Definition;
		int Count, LoadedAmmo;
	};

	struct FNpc
	{
		AFortPawn* Pawn;
		int Index, Serial;
		std::string Name;
		AFortInventory* Inventory;
		int InventoryIndex, InventorySerial;
		ULONGLONG Since;
		ULONGLONG DiedAt = 0;
		FVector At{};
		std::vector<FItem> Items{};
		UObject* Component = nullptr; // the blueprint's own, so it stays
		bool bArmed = false;
		bool bPerson = false;
	};

	struct FRow
	{
		std::string Name;
		std::vector<std::string> Groups;
	};

	inline std::vector<FNpc> Npcs;
	inline std::vector<FRow> Rows; // what the game's tables say about loot on death
	inline bool bOff = false;

	inline bool Same(UObject* Object, int Index, int Serial)
	{
		auto Item = GetItemByIndex(Index);
		return Object && Item && Item->Object == Object && Item->SerialNumber == Serial;
	}

	inline std::string Lower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		return Text;
	}

	// Where the game looks for the inventory: on the controller of a bot, or on the pawn of an animal.
	inline AFortInventory** GetInventorySlot(APawn* Pawn, AActor*& Owner)
	{
		for (AActor* Holder : { (AActor*)Pawn->GetController(), (AActor*)Pawn })
		{
			int Offset = Holder ? Holder->GetOffset("Inventory", false) : -1;

			if (Offset == -1)
				continue;

			Owner = Holder;
			return Holder->GetPtr<AFortInventory*>(Offset);
		}

		return nullptr;
	}

	inline void GiveInventory(APawn* Pawn, UObject* Component)
	{
		static FLogBudget Budget{ 25 };
		auto Name = Pawn->GetName();

		if (Name.starts_with("PlayerPawn_Athena") || Name.find("Phoebe") != std::string::npos) // players and our bots
			return;

		Npcs26::Add(Pawn, Component);

		if (Is2800())
			Bosses28::OnCame(Pawn);

		AActor* Owner = nullptr;
		auto Slot = GetInventorySlot(Pawn, Owner);

		if (!Slot)
		{
			if (Budget.Take())
				LOG_WARN(LogDev, "NPC loot: {} has no place for an inventory.", Name);

			return;
		}

		bool bMade = !*Slot;

		if (bMade)
		{
			static auto InventoryClass = FindObject<UClass>(L"/Script/FortniteGame.FortInventory");
			auto Made = GetWorld()->SpawnActor<AFortInventory>(InventoryClass, FTransform{}, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn, false, Owner));

			if (!Made)
				return;

			Made->GetInventoryType() = EFortInventoryType::World;
			*Slot = Made;
		}

		auto Inventory = *Slot;
		Npcs.push_back({ (AFortPawn*)Pawn, Pawn->InternalIndex, Vehicles26::GetSerial(Pawn), Name, Inventory, Inventory->InternalIndex, Vehicles26::GetSerial(Inventory), GetTickCount64() });
		Npcs.back().Component = Component;
		Npcs.back().bPerson = Name.find("PlayerPawn") != std::string::npos || Is2800() && ((UObject*)Pawn)->IsA(AFortPlayerPawn::StaticClass());

		if (Budget.Take())
			LOG_INFO(LogDev, "NPC loot: {} {} an inventory on {} (state {:x}).", Name, bMade ? "got" : "already had", Owner->GetName(), *((uint8*)Inventory + 0x5D) & 0xC); // 8: ready
	}

	inline void (__fastcall* OnSpawnedOriginal)(UObject* Component, APawn* Pawn) = nullptr;

	inline void __fastcall OnSpawnedHook(UObject* Component, APawn* Pawn)
	{
		if (Pawn && !bOff)
		{
			void* Address = nullptr;
			void* Both[] = { Pawn, Component };

			if (!FishBots::RunGuarded([](void* Context) { GiveInventory((APawn*)((void**)Context)[0], (UObject*)((void**)Context)[1]); }, Both, &Address))
			{
				bOff = true;
				LOG_ERROR(LogDev, "NPC loot: caught a crash at exe+0x{:x} while making an inventory.", __int64(Address) - __int64(GetModuleHandleW(0)));
			}
		}

		OnSpawnedOriginal(Component, Pawn);
	}

	inline void Install()
	{
		auto Addr = RvaOnBuild(26.30, 0x8EEBF44) | RvaOnBuild(28.00, 0x9C63BF8);
		static const uint8 Expected[] = { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };

		if (!Addr || std::string(GetCommandLineA()).find("-nonpcloot") != std::string::npos)
			return;

		if (memcmp((void*)Addr, Expected, sizeof(Expected)) || !Hooking::MinHook::Hook((PVOID)Addr, (PVOID)OnSpawnedHook, (PVOID*)&OnSpawnedOriginal, "NpcInventoryOnSpawned"))
			LOG_WARN(LogDev, "NPC loot: can't hook the AI's inventory.");
	}

	// The names of loot groups in a table row, also those in lists of the row.
	inline void FindGroups(const uint8* From, size_t Size, int Depth, std::vector<std::string>& Out)
	{
		std::vector<uint32> Values(Size / 4);

		if (Values.empty() || !Animals26::Read(From, Values.data(), Values.size() * 4))
			return;

		for (size_t i = 0; i < Values.size(); ++i)
		{
			if (Values[i] && (Values[i] >> 16) < 2048)
			{
				FName Name{};
				Name.ComparisonIndex.Value = Values[i];
				std::string Text;

				if (BytecodeDump26::TryNameToString(&Name, &Text) && Text.starts_with("Loot_") && std::find(Out.begin(), Out.end(), Text) == Out.end())
					Out.push_back(Text);
			}

			if (i % 2 || i + 3 >= Values.size() || Depth <= 0)
				continue;

			uint64 Pointer = Values[i] | (uint64)Values[i + 1] << 32;
			int Count = (int)Values[i + 2], Max = (int)Values[i + 3];

			if (Pointer > 0x10000 && Pointer < 0x7FFFFFFFFFFF && Count > 0 && Count <= 16 && Max >= Count && Max <= 32)
				FindGroups((uint8*)Pointer, 0x40, Depth - 1, Out);
		}
	}

	inline void ReadTables()
	{
		static int RowStructOffset = FindOffsetStruct("/Script/Engine.DataTable", "RowStruct");

		for (std::string Path : { "/Irwin/AI/AISpawnerData/LootData/AILootOnDeathDataTable_Irwin", "/HeistBaseGuards/DataTables/AILootOnDeathDataTable_HeistBaseGuards",
			"/Game/Athena/AI/Phoebe/ManagerData/AILootOnDeathDataTable" })
		{
			if (Is2800() && !Path.starts_with("/Game/")) // the others came and went with Chapter 4
				continue;

			auto Table = LoadObject<UDataTable>(Path + "." + Path.substr(Path.rfind('/') + 1), UDataTable::StaticClass());
			auto RowStruct = Table ? Table->Get<UStruct*>(RowStructOffset) : nullptr;

			if (!RowStruct)
			{
				LOG_WARN(LogDev, "NPC loot: can't load {}.", Path);
				continue;
			}

			Table->AddToRoot();
			auto Size = (size_t)(std::min)(RowStruct->GetPropertiesSize(), 0x400);
			LOG_INFO(LogDev, "NPC loot: {} has rows of {} (0x{:x} bytes).", Path, ((UObject*)RowStruct)->GetName(), Size);

			for (auto& Pair : Table->GetRowMap())
			{
				FName Key{};
				Key.ComparisonIndex = Pair.First.ComparisonIndex;
				FRow Row{ Key.ToString() };
				FindGroups(Pair.Second, Size, 2, Row.Groups);
				std::string Groups;

				for (auto& Group : Row.Groups)
					Groups += " " + Group;

				LOG_INFO(LogDev, "NPC loot: row {}:{}.", Row.Name, Groups.empty() ? " no groups" : Groups);
				Rows.push_back(Row);
			}
		}
	}

	// Groups of the loot tables in use that are named after one of our characters.
	inline void ReadGroups()
	{
		std::string Names;

		for (auto Table : UsedLootTierTables)
		{
			if (!Table || !Table->IsValidLowLevel())
				continue;

			for (auto& Pair : Table->GetRowMap<FFortLootTierData>())
			{
				if (!Pair.Second)
					continue;

				FName Group{};
				Group.ComparisonIndex = Pair.Second->GetTierGroup().ComparisonIndex;
				auto Name = Group.ToString();

				if (!Animals26::Has(Lower(Name), { "nug", "robert", "smackie", "irwin", "labrador", "llama", "wildlife", "heist", "guard", "boss", "npc", "creature", "vampire", "hench", "paprika", "medallion", "stronghold", "strongold", "society" })
					|| std::any_of(Rows.begin(), Rows.end(), [&](const FRow& Row) { return Row.Name == Name; }))
					continue;

				Rows.push_back({ Name, { Name } });
				Names += " " + Name;
			}
		}

		LOG_INFO(LogDev, "NPC loot: groups in {} loot tables:{}.", UsedLootTierTables.size(), Names.empty() ? " none" : Names);
	}

	// The rows for deaths name no groups we can read, so these go by the groups' names: guards and lieutenants of the heist bases have
	// their own. There is none for animals; they leave meat.
	inline std::vector<std::string> GetGroupsFor(const FNpc& Npc)
	{
		if (Is2800()) // they leave what they carried, and a boss its card
			return {};

		auto Name = Lower(Npc.Name);
		std::string Group;

		if (Name.find("labrador") != std::string::npos)
			Group = "Loot_AI_Llama_Eliminated";
		else if (Name.find("irwin") != std::string::npos)
			Group = "LTG_NPC_Item_S26_Meat";
		else if (Name.find("vampire") != std::string::npos)
			Group = "Loot_HeistBoss_VampGuru";
		else if (Name.find("bl_mega") != std::string::npos)
			Group = "Loot_HeistLT_Club_MegaCity";
		else if (Name.find("bl_slap") != std::string::npos)
			Group = "Loot_HeistLT_Club_SlappyShores";
		else if (Name.find("bl_temple") != std::string::npos)
			Group = "Loot_HeistLT_Club_Temple";
		else if (Name.find("heistguard") != std::string::npos && Name.find("_boss") != std::string::npos)
			Group = Npc.At.X > 0 ? "Loot_HeistBoss_Heart" : "Loot_HeistBoss_Diamond"; // Relentless Retreat is in the north, Sanguine Suites in the south
		else if (Name.find("heistguard") != std::string::npos)
		{
			Group = "Loot_HeistHench_AR";

			for (auto& Item : Npc.Items)
			{
				auto Gun = Lower(Item.Definition->GetName());

				if (Gun.find("shotgun") != std::string::npos)
					Group = "Loot_HeistHench_Shotgun";
				else if (Gun.find("smg") != std::string::npos)
					Group = "Loot_HeistHench_Smg";
			}
		}

		if (Group.empty() || std::none_of(Rows.begin(), Rows.end(), [&](const FRow& Row) { return Row.Name == Group; }))
			return {};

		return { Group };
	}

	inline void Remember(FNpc& Npc)
	{
		if (!Same(Npc.Inventory, Npc.InventoryIndex, Npc.InventorySerial))
			return;

		static UClass* Kept[] = { FindObject<UClass>(L"/Script/FortniteGame.FortWeaponMeleeItemDefinition"), FindObject<UClass>(L"/Script/FortniteGame.FortBuildingItemDefinition"),
			FindObject<UClass>(L"/Script/FortniteGame.FortEditToolItemDefinition") };
		auto& Entries = Npc.Inventory->GetItemList().GetReplicatedEntries();
		std::vector<FItem> Items;

		for (int i = 0; i < Entries.Num() && i < 30; ++i)
		{
			auto Entry = Entries.AtPtr(i, FFortItemEntry::GetStructSize());
			auto Definition = Entry->GetItemDefinition();

			if (Definition && std::none_of(std::begin(Kept), std::end(Kept), [&](UClass* Class) { return Class && Definition->IsA(Class); }))
				Items.push_back({ Definition, (std::max)(Entry->GetCount(), 1), Entry->GetLoadedAmmo() });
		}

		if (!Items.empty()) // the game may empty it on death
			Npc.Items = Items;
	}

	// Items a character should start with, from a list called Items (a count and the item).
	inline void AddListed(UObject* Holder, FNpc& Npc, std::string& Names)
	{
		static auto ItemClass = FindObject<UClass>(L"/Script/FortniteGame.FortWorldItemDefinition");
		int Offset = Holder ? Holder->GetOffset("Items", false) : -1, Size = FItemAndCount::GetStruct() ? FItemAndCount::GetStructSize() : 0;

		if (Offset == -1 || Size < 16)
			return;

		auto& List = Holder->Get<TArray<uint8>>(Offset);

		for (int i = 0; i < List.Num() && i < 20; ++i)
		{
			uint8 Copy[16]{};
			Animals26::Read((uint8*)List.Data + (size_t)i * Size, Copy, sizeof(Copy));
			auto Item = Npcs26::AsObject(*(uint64*)(Copy + 8));

			if (!Item || !Item->IsA(ItemClass))
				continue;

			Npc.Inventory->AddItem((UFortItemDefinition*)Item, nullptr, (std::max)(*(int*)Copy, 1));
			Names += " " + Item->GetName();
		}
	}

	inline bool HasGun(const FNpc& Npc)
	{
		static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
		auto& Entries = Npc.Inventory->GetItemList().GetReplicatedEntries();

		for (int i = 0; i < Entries.Num(); ++i)
		{
			auto Definition = Entries.AtPtr(i, FFortItemEntry::GetStructSize())->GetItemDefinition();

			if (Definition && RangedClass && Definition->IsA(RangedClass))
				return true;
		}

		return false;
	}

	// 28.00: the hired guards' own list holds nothing but a pickaxe. Which guns they should have isn't in anything we can read, so
	// these are our choice: the season's rifles and SMG, better ones for the elite guards.
	inline void GiveGuardGun(FNpc& Npc, std::string& Names)
	{
		static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
		bool bElite = Npc.Name.find("Elite") != std::string::npos;
		static const char* Guns[] = { "WID_Assault_Paprika_DPS_Athena", "WID_Assault_Paprika_Heavy_Athena", "WID_SMG_Paprika_DPS_Athena" };
		std::string Gun = Guns[rand() % 3];

		for (std::string Rarity : { bElite ? "_VR" : "_UC", "_R", "_UC", "_C" })
		{
			for (auto Object : RangedClass ? GetAllObjectsOfClass(RangedClass) : std::vector<UObject*>())
			{
				if (Object->GetName() != Gun + Rarity)
					continue;

				int Magazine = ((UFortWeaponItemDefinition*)Object)->GetClipSize();
				Npc.Inventory->AddItem((UFortItemDefinition*)Object, nullptr, 1, Magazine > 0 ? Magazine : 30);
				Names += " " + Object->GetName() + " (our choice)";
				return;
			}
		}

		Names += " (none of our guns is loaded)";
	}

	// Whoever still has nothing gets what their data says, and takes the gun in hand.
	inline void Arm(FNpc& Npc)
	{
		static FLogBudget Budget{ 25 };
		Npc.bArmed = true;

		if (!Same(Npc.Inventory, Npc.InventoryIndex, Npc.InventorySerial) || !Npc.bPerson) // animals carry nothing
			return;

		auto Controller = (UObject*)Npc.Pawn->GetController();
		auto& Entries = Npc.Inventory->GetItemList().GetReplicatedEntries();
		int Before = Entries.Num();
		std::string Names, Lists;

		if (!Before)
		{
			auto Startup = Controller ? SelfTest::GetObjectProp(Controller, "StartupInventory") : nullptr;
			AddListed(Startup, Npc, Names);

			if (Names.empty() || Is2800() && !HasGun(Npc))
				AddListed(Npc.Component, Npc, Names);

			bool bNoGun = Is2800() && !HasGun(Npc);

			if (bNoGun)
				GiveGuardGun(Npc, Names);

			if (!Names.empty())
				Npc.Inventory->Update();

			// What else its data has, for when this isn't it.
			for (UStruct* Class = Names.empty() || bNoGun ? Npc.Component->ClassPrivate : nullptr; Class && Lists.size() < 1500; Class = Class->GetSuperStruct())
			{
				for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
					Lists += std::format(" {}@0x{:x}", GetFNameOfProp(Property)->ToString(), *(int*)(__int64(Property) + Offsets::Offset_Internal));
			}

			Names += std::format(" (startup inventory {})", Startup ? Startup->GetName() : "none");
		}

		static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");
		std::string Held = "nothing";

		if (auto Weapon = Npc.Pawn->GetCurrentWeapon())
		{
			Held = Weapon->GetName();
		}
		else
		{
			for (int i = 0; i < Entries.Num(); ++i)
			{
				auto Entry = Entries.AtPtr(i, FFortItemEntry::GetStructSize());
				auto Definition = Entry->GetItemDefinition();

				if (!Definition || !RangedClass || !Definition->IsA(RangedClass))
					continue;

				auto Taken = Npc.Pawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)Definition, Entry->GetItemGuid());
				Held = Taken ? Taken->GetName() + " (we equipped it)" : "nothing, equipping " + Definition->GetName() + " failed";
				break;
			}
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "NPC loot: {} had {} items, now {}, holds {}. Added:{}.{}{}", Npc.Name, Before, Entries.Num(), Held, Names.empty() ? " nothing" : Names, Lists.empty() ? "" : " Its data has:", Lists);
	}

	inline bool IsDead(AFortPawn* Pawn)
	{
		int Offset = Pawn->GetOffset("bIsDying", false);
		return Offset != -1 && Pawn->ReadBitfieldValue(Offset, GetFieldMask(Pawn->GetProperty("bIsDying", false))) || Pawn->GetHealth() <= 0.f;
	}

	// Pickups that came up near here in the last seconds.
	inline int CountNewPickups(const FVector& At)
	{
		static FishBots::FnCall Age("/Script/Engine.Actor.GetGameTimeSinceCreation");
		static auto PickupClass = FindObject<UClass>(L"/Script/FortniteGame.FortPickup");
		auto Pickups = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PickupClass);
		int Count = 0;

		for (int i = 0; i < Pickups.Num(); ++i)
		{
			auto Pickup = Pickups.at(i);

			if (Pickup && Vehicles26::Distance(Pickup->GetActorLocation(), At) < 600 && Age.IsValid() && Age.Reset().Call(Pickup) && Age.Get<float>("ReturnValue", 99.f) < 4.f)
				++Count;
		}

		Pickups.Free();
		return Count;
	}

	inline void Drop(FFortItemEntry* Entry, const FVector& At)
	{
		PickupCreateData Data;
		Data.bToss = true;
		Data.ItemEntry = Entry;
		Data.SpawnLocation = At;
		Data.SourceType = EFortPickupSourceTypeFlag::GetOtherValue();
		Data.bRandomRotation = true;
		Data.bShouldFreeItemEntryWhenDeconstructed = true;
		AFortPickup::SpawnPickup(Data);
	}

	// An animal's body goes with the end of its death ability. That is refused for some of them, and then the body lay there for more
	// than half a minute, so take it away after a moment.
	struct FBody
	{
		AFortPawn* Pawn;
		int Index, Serial;
		ULONGLONG RemoveAt;
	};

	inline std::vector<FBody> Bodies;

	inline bool IsAnimal(const FNpc& Npc)
	{
		return !Npc.bPerson;
	}

	inline void RemoveBodies(ULONGLONG Time)
	{
		static FLogBudget Budget{ 20 };

		for (size_t i = Bodies.size(); i-- > 0;)
		{
			auto Body = Bodies[i];

			if (Time < Body.RemoveAt)
				continue;

			Bodies.erase(Bodies.begin() + i);

			if (!Same(Body.Pawn, Body.Index, Body.Serial) || Body.Pawn->IsActorBeingDestroyed())
				continue;

			if (Budget.Take())
				LOG_INFO(LogDev, "NPC loot: taking the body of {} away, the game left it.", Body.Pawn->GetName());

			Body.Pawn->K2_DestroyActor();
		}
	}

	// Its meat's table gives 5 to all of them. The game must have other numbers somewhere, so these are ours.
	inline int GetMostMeat(const FNpc& Npc)
	{
		return Npc.Name.find("Nug") != std::string::npos ? 1 : 2;
	}

	inline void DropLoot(FNpc& Npc)
	{
		static FLogBudget Budget{ 60 };
		int Theirs = CountNewPickups(Npc.At), Meat = 0;

		if (auto Killed = Is2800() ? Bosses28::FindBoss(Npc.Index, Npc.Serial) : nullptr; Killed && !Killed->Medallion.empty())
			Bosses28::Dead.insert(Killed->Medallion);

		std::string Names;

		if (IsAnimal(Npc))
			Bodies.push_back({ Npc.Pawn, Npc.Index, Npc.Serial, GetTickCount64() + 1500 });

		if (!Theirs)
		{
			auto Groups = GetGroupsFor(Npc);

			auto Boss = Is2800() ? Bosses28::FindBoss(Npc.Index, Npc.Serial) : nullptr;

			for (auto& Item : Npc.Items)
			{
				if (!Groups.empty()) // their gun is among the group's loot
					break;

				if (Boss && Item.Definition->GetName().starts_with("AGID_Keycard_Stronghold_")) // maybe of another vault, the right one follows
					continue;

				Drop(FFortItemEntry::MakeItemEntry(Item.Definition, Item.Count, Item.LoadedAmmo), Npc.At);
				Names += " " + Item.Definition->GetName();
			}

			for (auto Key : { Boss ? Bosses28::GetCard(Boss->Stronghold) : nullptr, Boss ? Bosses28::GetMedallion(Boss->Medallion) : nullptr })
			{
				if (!Key)
					continue;

				Drop(FFortItemEntry::MakeItemEntry(Key, 1), Npc.At);
				Names += " " + ((UObject*)Key)->GetName();
			}

			auto GameState = ((AFortGameModeAthena*)GetWorld()->GetGameMode())->GetGameStateAthena();

			for (auto& Group : Groups)
			{
				Names += " [" + Group + "]";

				for (auto& Loot : PickLootDrops(UKismetStringLibrary::Conv_StringToName(std::wstring(Group.begin(), Group.end()).c_str()), GameState->GetWorldLevel()))
				{
					if (Loot->GetItemDefinition() && Loot->GetItemDefinition()->GetName().find("Meat") != std::string::npos && ++Meat > GetMostMeat(Npc))
						continue;

					Names += " " + (Loot->GetItemDefinition() ? Loot->GetItemDefinition()->GetName() : "nothing");
					Drop(Loot.ItemEntry, Npc.At);
				}
			}
		}

		if (Budget.Take())
			LOG_INFO(LogDev, "NPC loot: {} died with {} items; {}.", Npc.Name, Npc.Items.size(),
				Theirs ? std::format("the game dropped {} pickups", Theirs) : Names.empty() ? "we know no loot for it" : "the game dropped nothing, so we dropped" + Names);
	}

	// Llamas get no inventory from the game, so OnSpawnedHook never hears of them. Their death still has loot.
	inline void AddAnimals()
	{
		for (auto& Animal : Animals26::Animals)
		{
			if (!Same(Animal.Actor, Animal.Index, Animal.Serial) || Animal.Actor->IsActorBeingDestroyed()
				|| std::any_of(Npcs.begin(), Npcs.end(), [&](const FNpc& Npc) { return Npc.Pawn == (AFortPawn*)Animal.Actor && Npc.Index == Animal.Index; }))
				continue;

			// A dead one was dealt with already.
			if (IsDead((AFortPawn*)Animal.Actor))
				continue;

			FNpc Npc{ (AFortPawn*)Animal.Actor, Animal.Index, Animal.Serial, Animal.Actor->GetName(), nullptr, -1, 0, GetTickCount64() };
			Npc.bArmed = true; // it has nothing to hold
			Npcs.push_back(Npc);
			static FLogBudget Budget{ 10 };

			if (Budget.Take())
				LOG_INFO(LogDev, "NPC loot: {} has no inventory, watching it for its loot.", Npc.Name);
		}
	}

	inline void TickUnguarded()
	{
		static bool bRead = false, bReadGroups = false;
		static ULONGLONG NextLook = 0;
		auto Time = GetTickCount64();

		if (!LivingWorld26::bStarted)
			return;

		if (!bRead) // before anybody joins
		{
			bRead = true;
			ReadTables();
			return;
		}

		if (!bReadGroups && !UsedLootTierTables.empty())
		{
			bReadGroups = true;
			ReadGroups();
		}

		RemoveBodies(Time);
		bool bLook = Time >= NextLook;

		if (bLook)
			NextLook = Time + 1000;

		if (bLook)
			AddAnimals();

		for (size_t i = 0; i < Npcs.size();)
		{
			auto& Npc = Npcs[i];

			if (Npc.DiedAt)
			{
				if (Time - Npc.DiedAt < 1500)
				{
					++i;
					continue;
				}

				auto Dead = Npc;
				Npcs.erase(Npcs.begin() + i);
				DropLoot(Dead);
				continue;
			}

			if (!Same(Npc.Pawn, Npc.Index, Npc.Serial) || Npc.Pawn->IsActorBeingDestroyed()) // put away, not killed
			{
				if (Same(Npc.Inventory, Npc.InventoryIndex, Npc.InventorySerial) && !Npc.Inventory->IsActorBeingDestroyed())
					Npc.Inventory->K2_DestroyActor();

				Npcs.erase(Npcs.begin() + i);
				continue;
			}

			if (Time - Npc.Since > 3000) // its health isn't set at first
			{
				bool bDead = IsDead(Npc.Pawn);

				if (!bDead && !Npc.bArmed)
					Arm(Npc);

				if (bLook || bDead)
					Remember(Npc);

				if (bDead)
				{
					Npc.DiedAt = Time;
					NpcKill26::OnDeath(Npc.Pawn);
					Npc.At = Npc.Pawn->GetActorLocation();
				}
			}

			++i;
		}
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;

		if (bOff || !OnSpawnedOriginal || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 100;
		FishBots::OnAnyHit = NpcKill26::OnHit;
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "NPC loot: caught a crash at exe+0x{:x}, so there is none this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
