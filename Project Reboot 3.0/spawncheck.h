#pragma once

// For the test match (botmatch.h): did the things that belong on this version's map turn up? Vehicles, vending machines and so on.
//
// The map says what belongs there wherever it can: a place for a vehicle needs a vehicle. Where it can't, a kind only has to be there
// if that version is known to have had it (the list is in testseasons.h). Otherwise it's a "skip", with what was seen.
//
// From Chapter 4 on the map only loads around players and bots, so everything is counted over the whole match, once per place.

#include "reboot.h"
#include "BuildingContainer.h"
#include "fishbots.h"
#include "FortGameModeAthena.h"
#include "FortLootPackage.h"
#include "GameplayStatics.h"
#include "KismetSystemLibrary.h"
#include "nav11.h"
#include "testmode.h"
#include "testseasons.h"
#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace SpawnCheck
{
	enum EState { Wait, Pass, Fail, Skip }; // as in botmatch.h

	enum EKind { Vehicles, VehiclePlaces, Vending, Benches, Vans, Drops, Caches, Llamas, Foraged, Campfires, Ziplines, Pumps, Boards, HoloChests, RareChests, Special, Chests, AmmoBoxes, Animals, People, Decor, Kinds, None = -1 };

	struct FClass
	{
		int Index = -1; // of the class, as addresses get used again
		int Kind = None;
	};

	inline std::set<std::array<int, 3>> Seen[Kinds]; // by place, for things that stand still
	inline std::set<int> Moving[Kinds]; // by number, for things that don't
	inline std::set<std::array<int, 3>> Filled; // vending machines with something to sell, and foraged places with something on them
	inline std::set<std::array<int, 3>> Slots; // vending machines that are filled when the match starts, not on use
	inline std::map<std::string, std::set<std::array<int, 3>>> Looks[2]; // of chests and ammo boxes, by class and mesh
	inline std::map<std::string, int> Names[Kinds]; // of the classes, with how many of each
	struct FGives { std::string Group; int Rolls = 0, Empty = 0, Guns = 0, Plain = 0; }; // what a kind of chest would give; Plain: below rare
	inline std::map<std::string, FGives> Gives; // by class
	inline int MostVehicles = 0; // at once
	inline bool bBroken = false;

	inline bool IsChild(UObject* Class, UClass* Parent)
	{
		for (auto Next = (UStruct*)Class; Parent && Next; Next = Next->GetSuperStruct())
		{
			if ((void*)Next == (void*)Parent)
				return true;
		}

		return false;
	}

	inline int FindKind(UObject* Class)
	{
		static auto VehicleClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");
		static auto SpawnerClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicleSpawner");
		static auto PlaceClass = FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldVehiclePointProvider");
		static auto BenchClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingItemWeaponUpgradeActor");
		static auto VanClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActorSpawnMachine");
		static auto DropClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaSupplyDrop");
		static auto ForagedClass = FindObject<UClass>(L"/Script/FortniteGame.BGAConsumableSpawner");
		static auto ZiplineClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase") ? FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase")
			: FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZipline"); // The older name.
		static auto PlayerPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		static auto GameplayActorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingGameplayActor");
		static auto CollectorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingItemCollectorActor");
		static auto ContainerClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingContainer");
		auto Name = Class->GetName();
		auto Has = [&](const char* Part) { return Name.find(Part) != std::string::npos; };

		if (IsChild(Class, VehicleClass))
			return Vehicles;

		if (IsChild(Class, SpawnerClass) || IsChild(Class, PlaceClass))
			return VehiclePlaces;

		if (IsChild(Class, PlayerPawnClass))
			return Has("Labrador") ? Llamas : People;

		// The walking one is a Labrador (BP_AIPawn_Labrador_C, 26.30).
		if ((Has("Llama") || Has("Labrador")) && (IsChild(Class, DropClass) || IsChild(Class, PawnClass)))
			return Llamas;

		if (IsChild(Class, PawnClass))
			return Has("Announcer") ? None : Animals; // FeedbackAnnouncerAthena is a body too (11.50)

		if (Has("MidMatchAssignedObjective_Interaction_LootCache"))
			return Caches;

		if (IsChild(Class, DropClass))
			return Has("Vault") ? None : Drops; // Those in the vaults of 12.x stand there from the start.

		if (IsChild(Class, ForagedClass))
			return Foraged;

		if (IsChild(Class, ZiplineClass))
			return Ziplines;

		if (IsChild(Class, VanClass))
			return Vans;

		if (Has("Spawner") || Has("Manager") || Has("Volume"))
			return None;

		if (IsChild(Class, BenchClass) || Has("UpgradeBench"))
			return Benches;

		// Not the ones that are only for show (Apollo_Prop_Commerce_VendingMachine_Drink_C).
		if (Has("VendingMachine") && (IsChild(Class, CollectorClass) || Has("StationProp")) || Has("MendingMachine") || Has("WeaponOMatic") || Has("Weapon-o-matic"))
			return Vending;

		if (Has("EnvCampFire"))
			return Campfires;

		if (Has("GasPump"))
			return Pumps;

		if (Has("JobBoard") || Has("BountyBoard"))
			return Boards;

		if (Has("KeysAndLocks_DisplayCase"))
			return HoloChests;

		if (Has("RareChest"))
			return RareChests;

		// The better chests of bases and vaults: faction chests, Cold Blooded Coffers, Oathbound, Seven and IO chests and so on (FISH, 31 December).
		if (IsChild(Class, ContainerClass) && (Has("FactionChest") || Has("Coffer") || Has("Footlocker") || Has("Chest") && !Has("Tiered_Chest") && !Has("BuriedChest") && !Has("Freezer")))
			return Special;

		if (IsChild(Class, ContainerClass) && Has("Tiered_Chest"))
			return Chests;

		if (IsChild(Class, ContainerClass) && Has("Tiered_Ammo"))
			return AmmoBoxes;

		return IsChild(Class, GameplayActorClass) ? Decor : None;
	}

	// How many of a machine's slots sell something, or -1 for the kinds that have no slots.
	inline int CountGoods(AActor* Machine)
	{
		static const std::string Struct = FindObject<UStruct>(L"/Script/FortniteGame.CollectorUnitInfo") ? "/Script/FortniteGame.CollectorUnitInfo" : "/Script/FortniteGame.ColletorUnitInfo";
		static auto Info = FindObject<UStruct>(Struct);
		static auto CollectorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingItemCollectorActor");

		if (!Info || !CollectorClass || !Machine->IsA(CollectorClass))
			return -1;

		static int Offset = Machine->GetOffset("ItemCollections", false), ItemOffset = FindOffsetStruct(Struct, "OutputItem", false), Size = Info->GetPropertiesSize();

		if (Offset == -1 || ItemOffset == -1 || Size <= 0)
			return -1;

		auto& Units = Machine->Get<TArray<uint8>>(Offset);
		int Count = 0;

		for (int i = 0; i < Units.Num() && i < 16; ++i)
			Count += *(UObject**)((uint8*)Units.Data + (size_t)i * Size + ItemOffset) != nullptr;

		return Count;
	}

	// Henchmen, bosses and characters are players' bodies without a player state. A bot that is just being made has none either, but a
	// controller of ours or no controller yet.
	inline bool IsPerson(AFortPawn* Pawn)
	{
		static int StateOffset = Pawn->GetOffset("PlayerState", false);
		auto Controller = (AController*)Pawn->GetController();

		if (Controller && Nav11::IsGuard(Controller))
			return true;

		// With our own bots we know them all, and henchmen may have a player state too (26.30, 30 December: five guards weren't counted).
		if (!FishBots::AllBots.empty())
		{
			static auto PlayerClass = FindObject<UClass>(L"/Script/Engine.PlayerController");

			if (!Controller || !PlayerClass || Controller->IsA(PlayerClass) || FishBots::NativeAI::HasPending())
				return false;
		}
		else if (StateOffset == -1 || Pawn->Get<UObject*>(StateOffset) || !Controller || Controller->GetPlayerState())
			return false;

		return std::none_of(FishBots::AllBots.begin(), FishBots::AllBots.end(), [&](auto Bot) { return (void*)Bot->Controller == (void*)Controller; });
	}

	inline std::string DescribeLook(ABuildingContainer* Box)
	{
		static int PartOffset = Box->GetOffset("StaticMeshComponent", false);
		auto Part = PartOffset != -1 ? Box->Get<UObject*>(PartOffset) : nullptr;

		if (!Part)
			return "";

		static int MeshOffset = Part->GetOffset("StaticMesh", false);
		auto Mesh = MeshOffset != -1 ? Part->Get<UObject*>(MeshOffset) : nullptr;
		return Mesh ? Mesh->GetName() : "";
	}

	inline std::array<int, 3> GetPlace(const FVector& At) { return { (int)At.X / 100, (int)At.Y / 100, (int)At.Z / 100 }; }

	// Rolls a chest's loot a few times without giving it to anybody.
	inline void TryLoot(ABuildingContainer* Chest)
	{
		auto& Kind = Gives[((UObject*)Chest->ClassPrivate)->GetName()];
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto Group = GameMode->RedirectLootTier(Chest->GetSearchLootTierGroup());
		Kind.Group = Group.ToString();
		std::map<std::string, int> Items;

		for (int i = 0; i < 10; ++i)
		{
			auto Loot = PickLootDrops(Group, GameState->GetWorldLevel(), -1, false);
			++Kind.Rolls;
			Kind.Empty += Loot.empty();

			for (auto& Drop : Loot)
			{
				auto Def = Drop.ItemEntry ? Drop.ItemEntry->GetItemDefinition() : nullptr;

				if (Def && FishBots::Brain::IsRealGun(Def))
				{
					++Kind.Guns;
					Kind.Plain += FishBots::Brain::Classify(Def).Rarity < 2;
					++Items[Def->GetName()];
				}

				if (Drop.ItemEntry)
					FFortItemEntry::FreeItemEntry(Drop.ItemEntry);
			}
		}

		std::string Text;

		for (auto& [Name, Number] : Items)
			Text += std::format(" {} x{}", Name, Number);

		LOG_INFO(LogDev, "[Test] {} has loot group {} ({}), 10 tries gave:{}.", ((UObject*)Chest->ClassPrivate)->GetName(), Chest->GetSearchLootTierGroup().ToString(), Kind.Group, Text.empty() ? " no gun" : Text);
	}

	inline void LookUnguarded()
	{
		static auto ActorClass = FindObject<UClass>(L"/Script/Engine.Actor");
		static std::unordered_map<UObject*, FClass> Classes;
		auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ActorClass);
		std::vector<FVector> Decors, Bushes;
		std::map<std::string, int> VehiclesNow;
		int VehicleCount = 0;

		for (int i = 0; i < Actors.Num(); ++i)
		{
			auto Actor = Actors.at(i);
			auto Class = Actor ? (UObject*)Actor->ClassPrivate : nullptr;

			if (!Class)
				continue;

			auto& Known = Classes[Class];

			if (Known.Index != Class->InternalIndex)
				Known = { Class->InternalIndex, FindKind(Class) };

			int Kind = Known.Kind;

			if (Kind == None || Actor->IsActorBeingDestroyed() || Kind == People && !IsPerson((AFortPawn*)Actor))
				continue;

			if (Kind == Vehicles)
			{
				++VehicleCount;
				++VehiclesNow[Class->GetName()];
				continue;
			}

			if (Kind == People || Kind == Animals || Kind == Llamas || Kind == Drops || Kind == Caches)
			{
				if (Moving[Kind].insert(Actor->InternalIndex).second)
					++Names[Kind][Class->GetName()];

				continue;
			}

			auto At = Actor->GetActorLocation();

			if (Kind == Decor)
			{
				Decors.push_back(At);
				continue;
			}

			auto Place = GetPlace(At);

			if (Kind == Chests || Kind == AmmoBoxes)
			{
				auto Box = (ABuildingContainer*)Actor;

				if (auto Look = Box->IsAlreadySearched() ? std::string() : DescribeLook(Box); !Look.empty()) // an open one looks different too
					Looks[Kind == AmmoBoxes][Class->GetName() + "/" + Look].insert(Place);

				continue;
			}

			if (Seen[Kind].insert(Place).second)
				++Names[Kind][Class->GetName()];

			if (Kind == Special && !Gives.contains(Class->GetName()))
				TryLoot((ABuildingContainer*)Actor);

			if (Kind == Foraged)
				Bushes.push_back(At);

			if (Kind == Vending)
			{
				if (int Goods = CountGoods(Actor); Goods >= 0)
				{
					Slots.insert(Place);

					if (Goods > 0)
						Filled.insert(Place);
				}
			}
		}

		Actors.Free();

		// They come and go with the map around the bots, so the most at once counts (27.11 made it 617 vehicles otherwise).
		if (VehicleCount > MostVehicles)
		{
			MostVehicles = VehicleCount;
			Names[Vehicles] = VehiclesNow;
		}

		// Something to eat on each place for it. Once seen is enough: the bots may break it later.
		for (auto& Bush : Bushes)
		{
			if (Filled.count(GetPlace(Bush)))
				continue;

			for (auto& One : Decors)
			{
				if (std::abs(One.X - Bush.X) < 200 && std::abs(One.Y - Bush.Y) < 200 && std::abs(One.Z - Bush.Z) < 300)
				{
					Filled.insert(GetPlace(Bush));
					break;
				}
			}
		}
	}

	// From Chapter 4 on the game asks for only 4 more pieces of map at a time, except while a player joins. Without one, the bots' scouts
	// were long gone before the chests around them had loaded, and no bot knew where to land (26.30, 29 December). So lift that limit
	// and wait for what is asked for, as a join does. Once a second in the lobby.
	inline void LoadMap()
	{
		static bool bBroken = false, bLifted = false;
		static FLogBudget Budget{ 40 };
		void* Address = nullptr;

		if (Fortnite_Version < 20 || bBroken)
			return;

		if (!bLifted)
		{
			bLifted = true;
			UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), L"wp.Runtime.MaxLoadingStreamingCells 10000", nullptr);

			FishBots::RunGuarded([](void*) {
				static FishBots::FnCall Read("/Script/Engine.KismetSystemLibrary.GetConsoleVariableIntValue");
				static auto Library = FindObject<UObject>(L"/Script/Engine.Default__KismetSystemLibrary");

				if (Library && Read.IsValid())
				{
					Read.Reset().Set("VariableName", FString(L"wp.Runtime.MaxLoadingStreamingCells")).Call(Library);
					LOG_INFO(LogDev, "[Test] pieces of map to load at a time: {}.", Read.Get<int>("ReturnValue", -1));
				}
			}, nullptr, &Address);
		}

		auto Start = GetTickCount64();

		if (!FishBots::RunGuarded([](void*) {
				static FishBots::FnCall Flush("/Script/Engine.GameplayStatics.FlushLevelStreaming");
				static auto Statics = FindObject<UObject>(L"/Script/Engine.Default__GameplayStatics");

				if (Statics && Flush.IsValid())
					Flush.Reset().Set<UObject*>("WorldContextObject", GetWorld()).Call(Statics);
			}, nullptr, &Address))
		{
			bBroken = true;
			LOG_ERROR(LogDev, "[Test] caught a crash while loading the map at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
		else if (GetTickCount64() - Start > 20 && Budget.Take())
		{
			LOG_INFO(LogDev, "[Test] waited {} ms for the map.", GetTickCount64() - Start);
		}
	}

	// How much of the map the game has loaded. On 26.30 the island didn't load in a match without players (29 December): are its pieces
	// not asked for, not loaded, or loaded and not shown?
	inline void LogMap()
	{
		static int ListOffset = GetWorld()->GetOffset("StreamingLevels", false);

		if (ListOffset == -1)
			return;

		auto& List = GetWorld()->Get<TArray<UObject*>>(ListOffset);
		int Wanted = 0, Loaded = 0, Shown = 0;

		for (int i = 0; i < List.Num(); ++i)
		{
			auto Piece = List.at(i);

			if (!Piece)
				continue;

			static int LoadedOffset = Piece->GetOffset("LoadedLevel", false), WantedOffset = Piece->GetOffset("bShouldBeLoaded", false);
			static auto WantedMask = WantedOffset != -1 ? GetFieldMask(Piece->GetProperty("bShouldBeLoaded", false)) : 0;
			auto Level = LoadedOffset != -1 ? Piece->Get<UObject*>(LoadedOffset) : nullptr;
			Wanted += WantedOffset != -1 && Piece->ReadBitfieldValue(WantedOffset, WantedMask);

			if (!Level)
				continue;

			++Loaded;
			static int ShownOffset = Level->GetOffset("bIsVisible", false);
			static auto ShownMask = ShownOffset != -1 ? GetFieldMask(Level->GetProperty("bIsVisible", false)) : 0;
			Shown += ShownOffset != -1 && Level->ReadBitfieldValue(ShownOffset, ShownMask);
		}

		LOG_INFO(LogDev, "[Test] the map: {} pieces listed, {} wanted, {} loaded, {} shown; {} chests and ammo boxes.", List.Num(), Wanted, Loaded, Shown,
			Nav11::FindActors(L"/Script/FortniteGame.BuildingContainer").size());

		// Which kinds, as the scouts only look for some of them.
		static size_t Most = 0;
		std::map<std::string, int> Kinds;
		auto Containers = Nav11::FindActors(L"/Script/FortniteGame.BuildingContainer");

		if (Containers.size() < Most + 200)
			return;

		Most = Containers.size();

		for (auto Container : Containers)
			++Kinds[((UObject*)Container->ClassPrivate)->GetName() + (Container->GetName().find("Chest") != std::string::npos ? "*" : "")];

		std::vector<std::pair<int, std::string>> Sorted;

		for (auto& [Name, Count] : Kinds)
			Sorted.push_back({ Count, Name });

		std::sort(Sorted.rbegin(), Sorted.rend());
		std::string Text;

		for (size_t i = 0; i < Sorted.size() && i < 15; ++i)
			Text += std::format(" {}x {}", Sorted[i].first, Sorted[i].second);

		LOG_INFO(LogDev, "[Test] containers (* counts for the scouts):{}, places with a name: {}.", Text, Nav11::FindActors(L"/Script/FortniteGame.FortPoiVolume").size());
	}

	// Called once a second by the test. A crash in here must not end the test.
	inline void Look()
	{
		static ULONGLONG Next = 0;
		static int Crashes = 0;
		void* Address = nullptr;

		if (bBroken || GetTickCount64() < Next)
			return;

		auto Start = GetTickCount64();
		static int Maps = 0;

		if (++Maps <= 30 && !FishBots::RunGuarded([](void*) { LogMap(); }, nullptr, &Address))
			Maps = 30;


		if (!FishBots::RunGuarded([](void*) { LookUnguarded(); }, nullptr, &Address))
		{
			bBroken = ++Crashes >= 3;
			LOG_ERROR(LogDev, "[Test] caught a crash while counting what is on the map at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}

		auto Took = GetTickCount64() - Start;
		Next = GetTickCount64() + (std::max)(10000ull, Took * 100); // at most 1% of the time
		static bool bLogged = false;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogDev, "[Test] counting what is on the map took {} ms.", Took);
		}
	}

	inline int Count(int Kind) { return Kind == Vehicles ? MostVehicles : (int)(Seen[Kind].size() + Moving[Kind].size()); }

	// The most common classes, so that a wrong count or a wrong rule can be recognised.
	inline std::string ListNames(int Kind)
	{
		std::vector<std::pair<int, std::string>> Sorted;
		std::string Text;

		for (auto& [Name, Number] : Names[Kind])
			Sorted.push_back({ Number, Name });

		std::sort(Sorted.rbegin(), Sorted.rend());

		for (size_t i = 0; i < Sorted.size() && i < 4; ++i)
			Text += std::format("{}{} {}", i ? ", " : "", Sorted[i].first, Sorted[i].second);

		if (Sorted.size() > 4)
			Text += std::format(", {} more kinds", Sorted.size() - 4);

		return Text.empty() ? "" : ": " + Text;
	}

	struct FResult { const char* Name; int State; std::string Detail; };

	// bMapLoaded: enough of the island was loaded to miss something there. At the end what is missing counts as failed.
	inline std::vector<FResult> Judge(bool bEnd, bool bMapLoaded)
	{
		std::vector<FResult> Results;
		if (bBroken)
		{
			for (auto Name : { "vehicles", "vending_machines", "upgrade_benches", "reboot_vans", "supply_drops", "combat_caches", "llamas", "foraged_items", "characters", "animals",
				"campfires", "ziplines", "gas_pumps", "bounty_boards", "holo_chests", "special_chests", "rare_chests", "rare_ammo_boxes" })
				Results.push_back({ Name, Skip, "counting crashed" });

			return Results;
		}

		auto Because = [](const TestSeasons::FRule& Rule) { return Rule.Note.empty() ? std::string() : " (" + Rule.Note + ")"; };

		// A kind that only has to be there, or must not be.
		auto Rate = [&](const char* Name, int Found, const std::string& Detail) {
			auto Rule = TestSeasons::Get(Name);

			if (Rule.Wanted == TestSeasons::Nothing)
			{
				if (!bEnd)
					Results.push_back({ Name, Wait, Detail });
				else if (Found > 0)
					Results.push_back({ Name, Fail, Detail + ", but this version should have none" + Because(Rule) });
				else
					Results.push_back({ Name, bMapLoaded ? Pass : Skip, bMapLoaded ? "none, as it should be" : "none, but too little of the map was loaded to tell" });
			}
			else if (Found >= Rule.Least)
				Results.push_back({ Name, Pass, Detail });
			else if (!bEnd)
				Results.push_back({ Name, Wait, Detail });
			else if (Rule.Wanted == TestSeasons::Maybe)
				Results.push_back({ Name, Skip, Detail + ", and not sure if this version had them" + Because(Rule) });
			else if (!bMapLoaded)
				Results.push_back({ Name, Skip, Detail + ", but too little of the map was loaded to tell" });
			else
				Results.push_back({ Name, Fail, Detail + ", but this version had them" + Because(Rule) });
		};
		auto There = [&](const char* Name, int Kind, const char* What) {
			int Found = Count(Kind);
			Rate(Name, Found, Found ? std::format("{} {}{}", Found, What, ListNames(Kind)) : "none");
		};

		// Vehicles. From Chapter 4 on they only park near a player or bot, and not every place gets one.
		{
			int Places = Count(VehiclePlaces), Found = Count(Vehicles);
			int Needed = Fortnite_Version >= 11 ? 1 : (std::max)(1, Places / 2); // Not every place on the map is for this season's vehicles.
			auto Detail = std::format("{} vehicles, {} places for them on the loaded map{}", Found, Places, ListNames(Vehicles));

			if (Places > 0 && Found < Needed && bEnd && !bMapLoaded)
				Results.push_back({ "vehicles", Skip, Detail + ", but no bot came near them" });
			else if (Places > 0)
				Results.push_back({ "vehicles", Found >= Needed ? Pass : bEnd ? Fail : Wait, Detail });
			else
				There("vehicles", Vehicles, "vehicles");
		}

		// Vending machines. Chapter 2 began without them, but the map kept the old ones, which the server removes.
		{
			int WithSlots = (int)Slots.size();
			int Good = (int)std::count_if(Slots.begin(), Slots.end(), [](auto& Place) { return Filled.count(Place) != 0; });

			int Wanted = Fortnite_Version >= 27 && Fortnite_Version < 28 ? 60 : 90; // Season OG leaves 26.66% of the places empty.

			if (WithSlots > 0 && TestSeasons::Get("vending_machines").Wanted != TestSeasons::Nothing)
				Results.push_back({ "vending_machines", Good * 100 >= WithSlots * Wanted ? Pass : bEnd ? Fail : Wait, std::format("{} of {} machines have something to sell", Good, WithSlots) });
			else
				There("vending_machines", Vending, "machines, not tried whether they sell");
		}

		There("upgrade_benches", Benches, "benches");
		There("reboot_vans", Vans, "vans");
		There("supply_drops", Drops, "drops came down");
		There("combat_caches", Caches, "caches came down");
		There("llamas", Llamas, "llamas");

		if (int Places = Count(Foraged); Places > 0 && TestSeasons::Get("foraged_items").Wanted != TestSeasons::Nothing)
		{
			int Good = (int)std::count_if(Seen[Foraged].begin(), Seen[Foraged].end(), [](auto& Place) { return Filled.count(Place) != 0; });
			auto Rule = TestSeasons::Get("foraged_items");
			bool bSure = bMapLoaded && Rule.Wanted == TestSeasons::Want;
			Results.push_back({ "foraged_items", Good * 10 >= Places * 7 ? Pass : !bEnd ? Wait : bSure ? Fail : Skip,
				std::format("{} of {} places have one{}{}", Good, Places, ListNames(Foraged), Because(Rule)) });
		}
		else
			There("foraged_items", Foraged, "places");

		There("characters", People, "henchmen, bosses or characters");
		There("animals", Animals, "animals");
		There("campfires", Campfires, "campfires");
		There("ziplines", Ziplines, "ziplines and ascenders");
		There("gas_pumps", Pumps, "pumps");
		There("bounty_boards", Boards, "boards");
		There("holo_chests", HoloChests, "cases, not opened");

		{
			auto Rule = TestSeasons::Get("special_chests");
			auto Detail = Count(Special) ? std::format("{} better chests{}", Count(Special), ListNames(Special)) : std::string("none");
			bool bWrong = false;

			for (auto& [Name, Kind] : Gives)
			{
				Detail += std::format("; {} tries of {} gave {} guns, {} of them below rare{}", Kind.Rolls, Name, Kind.Guns, Kind.Plain, Kind.Empty ? std::format(", {} times nothing", Kind.Empty) : std::string());
				bWrong |= Kind.Empty > 0 || Kind.Plain > 0 && Name.find("FactionChest") != std::string::npos; // Those are known to give rare or better.
			}

			if (bWrong && bEnd)
				Results.push_back({ "special_chests", Fail, Detail });
			else
				Rate("special_chests", Count(Special), Detail);
		}

		// The blue chest and the big ammo box (FISH): since 11.00 one of them now and then takes the place of a normal one. They look
		// different, so any look but the most common one of its class counts. (Themed chests are classes of their own.)
		for (int Ammo = 0; Ammo < 2; ++Ammo)
		{
			size_t All = 0, Usual = 0;
			std::map<std::string, size_t> Most; // by class
			std::string Text;

			for (auto& [Look, Places] : Looks[Ammo])
			{
				All += Places.size();
				auto& Best = Most[Look.substr(0, Look.find('/'))];
				Best = (std::max)(Best, Places.size());
				Text += std::format("{}{} {}", Text.empty() ? "" : ", ", Places.size(), Look);
			}

			for (auto& [Class, Number] : Most)
				Usual += Number;

			int Rare = (int)(All - Usual) + (Ammo ? 0 : Count(RareChests));
			auto Detail = std::format("{} rare of {}{}", Rare, All + (Ammo ? 0 : Count(RareChests)), Text.empty() ? "" : ": " + Text);

			Rate(Ammo ? "rare_ammo_boxes" : "rare_chests", Rare, Detail);
		}

		return Results;
	}
}
