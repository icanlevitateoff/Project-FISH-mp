#include "FortLootPackage.h"
#include "ammo26.h"
#include "fishbots.h"
#include "fortnitemares26.h"

#include "DataTable.h"
#include "KismetMathLibrary.h"
#include "FortWeaponItemDefinition.h"
#include "UObjectArray.h"
#include "GameplayTagContainer.h"
#include "FortGameModeAthena.h"
#include "FortLootLevel.h"
#include <algorithm>
#include <format>
#include <map>
#include <set>

struct FFortGameFeatureLootTableData
{
    TSoftObjectPtr<UDataTable> LootTierData;
    TSoftObjectPtr<UDataTable> LootPackageData;
};

#define LOOTING_MAP_TYPE std::map // uhhh // TODO (Milxnor) switch bad to map

template <typename RowStructType = uint8>
void CollectDataTablesRows(const std::vector<UDataTable*>& DataTables, LOOTING_MAP_TYPE<FName, RowStructType*>* OutMap, std::function<bool(FName, RowStructType*)> Check = []() { return true; })
{
    std::vector<UDataTable*> DataTablesToIterate;

    static auto CompositeDataTableClass = FindObject<UClass>(L"/Script/Engine.CompositeDataTable");

    for (UDataTable* DataTable : DataTables)
    {
        if (!Addresses::LoadAsset && !DataTable->IsValidLowLevel())
        {
            // LOG_INFO(LogDev, "INvalid table!");
            continue; // Remove from vector?
        }

        // if (auto CompositeDataTable = Cast<UCompositeDataTable>(DataTable))
        if (DataTable->IsA(CompositeDataTableClass))
        {
            auto CompositeDataTable = DataTable;

            static auto ParentTablesOffset = CompositeDataTable->GetOffset("ParentTables");
            auto& ParentTables = CompositeDataTable->Get<TArray<UDataTable*>>(ParentTablesOffset);

            for (int i = 0; i < ParentTables.Num(); ++i)
            {
                if (auto Parent = ParentTables.at(i); Parent && Parent->IsValidLowLevel())
                {
                    Parent->AddToRoot(); // Only the composite was rooted; a GC freed a parent mid-match on 26.30.
                    DataTablesToIterate.push_back(Parent);
                }
            }
        }

        DataTablesToIterate.push_back(DataTable);
    }

    for (auto CurrentDataTable : DataTablesToIterate)
    {
        if (!CurrentDataTable || !CurrentDataTable->IsValidLowLevel())
            continue;

        for (TPair<FName, uint8_t*>& CurrentPair : CurrentDataTable->GetRowMap())
        {
            if (Check(CurrentPair.Key(), (RowStructType*)CurrentPair.Value()))
            {
                // LOG_INFO(LogDev, "Setting key with {} comp {} num: {} then iterating through map!", CurrentPair.Key().ToString(), CurrentPair.Key().ComparisonIndex.Value, CurrentPair.Key().Number);
                (*OutMap)[CurrentPair.Key()] = (RowStructType*)CurrentPair.Value();

                /* for (auto PairInOutMap : *OutMap)
                {
                    // LOG_INFO(LogDev, "Current Row Key {} comp {} num: {}!", PairInOutMap.first.ToString(), PairInOutMap.first.ComparisonIndex.Value, PairInOutMap.first.Number);
                } */
            }
        }
    }
}

float GetAmountOfLootPackagesToDrop(FFortLootTierData* LootTierData, int OriginalNumberLootDrops)
{
    if (LootTierData->GetLootPackageCategoryMinArray().Num() != LootTierData->GetLootPackageCategoryWeightArray().Num()
        || LootTierData->GetLootPackageCategoryMinArray().Num() != LootTierData->GetLootPackageCategoryMaxArray().Num()
        )
        return 0;

    // return OriginalNumberLootDrops;

    float MinimumLootDrops = 0;

    if (LootTierData->GetLootPackageCategoryMinArray().Num() > 0)
    {
        for (int i = 0; i < LootTierData->GetLootPackageCategoryMinArray().Num(); ++i)
        {
            // Fortnite does more here, we need to figure it out.
            MinimumLootDrops += LootTierData->GetLootPackageCategoryMinArray().at(i);
        }
    }

    if (MinimumLootDrops > OriginalNumberLootDrops)
    {
        LOG_INFO(LogLoot, "Requested {} loot drops but minimum drops is {} for loot package {}", OriginalNumberLootDrops, MinimumLootDrops, LootTierData->GetLootPackage().ToString());
        // Fortnite doesn't return here?
    }

    int SumLootPackageCategoryWeightArray = 0;

    if (LootTierData->GetLootPackageCategoryWeightArray().Num() > 0)
    {
        for (int i = 0; i < LootTierData->GetLootPackageCategoryWeightArray().Num(); ++i)
        {
            // Fortnite does more here, we need to figure it out.

            if (LootTierData->GetLootPackageCategoryWeightArray().at(i) > 0)
            {
                auto LootPackageCategoryMaxArrayIt = LootTierData->GetLootPackageCategoryMaxArray().at(i);

                float IDK = 0; // TODO

                if (LootPackageCategoryMaxArrayIt < 0 || IDK < LootPackageCategoryMaxArrayIt)
                {
                    SumLootPackageCategoryWeightArray += LootTierData->GetLootPackageCategoryWeightArray().at(i);
                }
            }
        }
    }

    // if (MinimumLootDrops < OriginalNumberLootDrops) // real commeneted one to one
    {
        // IDK

        while (SumLootPackageCategoryWeightArray > 0)
        {
            // HONESTLY IDEK WHAT FORTNITE DOES HERE

            float v29 = (float)rand() * 0.000030518509f;

            float v35 = (int)(float)((float)((float)((float)SumLootPackageCategoryWeightArray * v29)
                + (float)((float)SumLootPackageCategoryWeightArray * v29))
                + 0.5f) >> 1;

            // OutLootTierInfo->Hello++;
            MinimumLootDrops++;

            if (MinimumLootDrops >= OriginalNumberLootDrops)
                return MinimumLootDrops;

            SumLootPackageCategoryWeightArray--;
        }

        /* if (MinimumLootDrops < OriginalNumberLootDrops)
        {
            std::cout << std::format("Requested {} loot drops but maximum drops is {} for loot package {}\n", OriginalNumberLootDrops, MinimumLootDrops, LootTierData->LootPackage.ToString());
        } */
    }

    return MinimumLootDrops;
}

/*struct UFortLootPackage
{
    int CurrentIdx = 0;
    std::vector<FFortItemEntry> ItemEntries;
}; */

FFortLootTierData* PickLootTierData(const std::vector<UDataTable*>& LTDTables, FName LootTierGroup, int ForcedLootTier = -1, FName* OutRowName = nullptr) // Fortnite returns the row name and then finds the tier data again, but I really don't see the point of this.
{
    if (UsedLootTierTables.size() != LTDTables.size())
        UsedLootTierTables = LTDTables;

    // This like isn't right, at all.

    float LootTier = ForcedLootTier;

    if (LootTier == -1)
    {
        // LootTier = ??
    }
    else
    {
        // buncha code im too lazy to reverse
    }

    // if (fabs(LootTier) <= 0.0000000099999999f)
      //  return 0;

    int Multiplier = LootTier == -1 || HasNewLoot() || HasOldLootFixes() ? 1 : LootTier; // Idk i think we need to fill out the code above for this to work properly maybe

    LOOTING_MAP_TYPE<FName, FFortLootTierData*> TierGroupLTDs;

    CollectDataTablesRows<FFortLootTierData>(LTDTables, &TierGroupLTDs, [&](FName RowName, FFortLootTierData* TierData) -> bool {
        if (LootTierGroup == TierData->GetTierGroup())
        {
            if ((LootTier == -1 ? true : LootTier == TierData->GetLootTier()))
            {
                return true;
            }
        }

        return false;
        });

    // LOG_INFO(LogDev, "TierGroupLTDs.size(): {}", TierGroupLTDs.size());

    FFortLootTierData* ChosenRowLootTierData = PickWeightedElement<FName, FFortLootTierData*>(TierGroupLTDs,
        [](FFortLootTierData* LootTierData) -> float { return LootTierData->GetWeight(); }, RandomFloatForLoot, -1,
        true, Multiplier, OutRowName);

    return ChosenRowLootTierData;
}

// A row that belongs to Fortnitemares, while that is switched off. The tables stay loaded for good, so a row is only read once.
static bool IsHiddenRow(FFortLootPackageData* Row)
{
    if (!Fortnitemares26::IsHidden())
        return false;

    static std::map<FFortLootPackageData*, bool> Known;
    auto [Found, bNew] = Known.try_emplace(Row, false);

    if (bNew)
    {
        auto& Call = Row->GetLootPackageCall();
        auto& Path = Row->GetItemDefinition().SoftObjectPtr.ObjectID;
        Found->second = Fortnitemares26::IsPartOfIt(Row->GetLootPackageID().ToString()) || Call.Data.Num() > 1 && Fortnitemares26::IsPartOfIt(Call.ToString())
            || Call.Data.Num() <= 1 && Fortnitemares26::IsPartOfIt(Path.AssetPathName.ToString());
    }

    return Found->second;
}

void PickLootDropsFromLootPackage(const std::vector<UDataTable*>& LPTables, const FName& LootPackageName, std::vector<LootDrop>* OutEntries, int LootPackageCategory = -1, int WorldLevel = 0, bool bPrint = false, bool bCombineDrops = true)
{
    if (!OutEntries)
        return;

    LOOTING_MAP_TYPE<FName, FFortLootPackageData*> LootPackageIDMap;

    CollectDataTablesRows<FFortLootPackageData>(LPTables, &LootPackageIDMap, [&](FName RowName, FFortLootPackageData* LootPackage) -> bool {
        if (LootPackage->GetLootPackageID() != LootPackageName)
        {
            return false;
        }

        if (LootPackageCategory != -1 && LootPackage->GetLootPackageCategory() != LootPackageCategory) // idk if proper
        {
            return false;
        }

        if (WorldLevel >= 0)
        {
            if (LootPackage->GetMaxWorldLevel() >= 0 && WorldLevel > LootPackage->GetMaxWorldLevel())
                return 0;

            if (LootPackage->GetMinWorldLevel() >= 0 && WorldLevel < LootPackage->GetMinWorldLevel())
                return 0;
        }

        return !IsHiddenRow(LootPackage);
        });

    if (LootPackageIDMap.size() == 0)
    {
        if (bPrint)
        {
            LOG_INFO(LogLoot, "Loot package {} has no rows for category {} at world level {}.", LootPackageName.ToString(), LootPackageCategory, WorldLevel);
        }

        return;
    }

    FName PickedPackageRowName;
    FFortLootPackageData* PickedPackage = PickWeightedElement<FName, FFortLootPackageData*>(LootPackageIDMap,
        [](FFortLootPackageData* LootPackageData) -> float { return LootPackageData->GetWeight(); }, RandomFloatForLoot,
        -1, true, 1, &PickedPackageRowName, bPrint);

    if (!PickedPackage)
        return;

    if (bPrint)
        LOG_INFO(LogLoot, "PickLootDropsFromLootPackage selected package {} with loot package category {} with weight {} from LootPackageIDMap of size: {}", PickedPackageRowName.ToString(), LootPackageCategory, PickedPackage->GetWeight(), LootPackageIDMap.size());

    if (PickedPackage->GetLootPackageCall().Data.Num() > 1)
    {
        if (PickedPackage->GetCount() > 0)
        {
            int v9 = 0;

            while (v9 < PickedPackage->GetCount())
            {
                int LootPackageCategoryToUseForLPCall = 0; // hmm

                PickLootDropsFromLootPackage(LPTables,
                    PickedPackage->GetLootPackageCall().Data.Data ? UKismetStringLibrary::Conv_StringToName(PickedPackage->GetLootPackageCall()) : FName(0),
                    OutEntries, LootPackageCategoryToUseForLPCall, WorldLevel, bPrint
                );

                v9++;
            }
        }

        return;
    }

    auto ItemDefinition = PickedPackage->GetItemDefinition().Get(UFortItemDefinition::StaticClass(), true);

    if (!ItemDefinition)
    {
        LOG_INFO(LogLoot, "Loot Package {} does not contain a LootPackageCall or ItemDefinition.", PickedPackage->GetLootPackageID().ToString());
        return;
    }

    auto WeaponItemDefinition = Cast<UFortWeaponItemDefinition>(ItemDefinition);
    int LoadedAmmo = WeaponItemDefinition ? WeaponItemDefinition->GetClipSize() : 0; // we shouldnt set loaded ammo here techinally

    auto WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);

    if (!WorldItemDefinition) // hahahah not proper!!
    {
        // Apples, mushrooms and so on are wrappers around the thing that grows there (BGA.h), not items for an inventory.
        static auto WrapperClass = FindObject<UClass>(L"/Script/FortniteGame.BGAConsumableWrapperItemDefinition");
        bool bGrows = WrapperClass && ItemDefinition->IsA(WrapperClass);

        if (bPrint)
            LOG_INFO(LogLoot, "{} is no world item{}, {} in the row.", ItemDefinition->GetFullName(), bGrows ? " but grows on the map" : "", PickedPackage->GetCount());

        if (bGrows)
            OutEntries->push_back(LootDrop(FFortItemEntry::MakeItemEntry(ItemDefinition, 1, 0, MAX_DURABILITY, 0)));

        return;
    }

    int ItemLevel = UFortLootLevel::GetItemLevel(WorldItemDefinition->GetLootLevelData(), WorldLevel);

    int CountMultiplier = 1;
    int FinalCount = CountMultiplier * PickedPackage->GetCount();

    if (FinalCount > 0)
    {
        int FinalItemLevel = 0;

        if (ItemLevel >= 0)
            FinalItemLevel = ItemLevel;

        while (FinalCount > 0)
        {
            int MaxStackSize = (std::max)(1, (int)ItemDefinition->GetMaxStackSize()); // With 0 this would never end.

            int CurrentCountForEntry = MaxStackSize;

            if (FinalCount <= MaxStackSize)
                CurrentCountForEntry = FinalCount;

            if (CurrentCountForEntry <= 0)
                CurrentCountForEntry = 0;

            auto ActualItemLevel = WorldItemDefinition->PickLevel(FinalItemLevel);

            bool bHasCombined = false;

            if (bCombineDrops)
            {
                for (auto& CurrentLootDrop : *OutEntries)
                {
                    if (CurrentLootDrop->GetItemDefinition() == ItemDefinition)
                    {
                        int NewCount = CurrentLootDrop->GetCount() + CurrentCountForEntry;

                        if (NewCount <= ItemDefinition->GetMaxStackSize())
                        {
                            bHasCombined = true;
                            CurrentLootDrop->GetCount() = NewCount;
                        }
                    }
                }
            }

            if (!bHasCombined)
            {
                OutEntries->push_back(LootDrop(FFortItemEntry::MakeItemEntry(ItemDefinition, CurrentCountForEntry, LoadedAmmo, MAX_DURABILITY, ActualItemLevel)));
            }

            if (Engine_Version >= 424)
            {
                /*

                Alright, so Fortnite literally doesn't reference the first loot package category for chests and floor loot (didnt check rest).
                Usually the first loot package category in our case is ammo, so this is quite weird.
                I have no clue how Fortnite would actually add the ammo.

                Guess what, on the chapter 2 new loot tier groups, like FactionChests, they don't even have a package which has ammo as its loot package call.

                */

                bool IsWeapon = PickedPackage->GetLootPackageID().ToString().contains(".Weapon.") && WeaponItemDefinition; // ONG?

                if (IsWeapon)
                {
                    auto AmmoData = WeaponItemDefinition->GetAmmoData();

                    if (AmmoData)
                    {
                        int AmmoCount = Ammo26::GetCount(WeaponItemDefinition, AmmoData);

                        OutEntries->push_back(LootDrop(FFortItemEntry::MakeItemEntry(AmmoData, AmmoCount)));
                    }
                }
            }

            if (bPrint)
            {
                LOG_INFO(LogLoot, "Adding Item: {}", ItemDefinition->GetPathName());
            }

            FinalCount -= CurrentCountForEntry;
        }
    }
}

// #define brudda

// A garbage FName (from an object caught mid-load or mid-GC) crashes the engine's name lookup. Every real name index
// is at most the index of a name we create right now, since new names are appended to the end of the pool.
static bool IsNameIndexSane(const FSoftObjectPath& Path)
{
    static uint32 MaxIndex = 0;
    static int MaxIndexListen = -1;

    if (MaxIndexListen != Globals::AmountOfListens || MaxIndex == 0)
    {
        MaxIndexListen = Globals::AmountOfListens;
        std::wstring Probe = L"FishMP_NameProbe_" + std::to_wstring(GetTickCount64());
        MaxIndex = UKismetStringLibrary::Conv_StringToName(Probe.c_str()).ComparisonIndex.Value;
    }

    auto Check = [](const FName& Name) { return Name.ComparisonIndex.Value <= MaxIndex && Name.Number < 0x10000000; };

#ifdef ABOVE_S20
    return AreNamesFourBytes() ? Path.AssetPathName.ComparisonIndex.Value <= MaxIndex && Path.AssetPathName.Number <= MaxIndex : Check(Path.AssetPathName) && (!HasPathAssetName() || Check(Path.AssetName));
#else
    return Check(Path.AssetPathName);
#endif
}

void LogContainerGroups()
{
    std::map<std::string, std::string> Groups;
    LOOTING_MAP_TYPE<FName, FFortLootTierData*> Rows;
    CollectDataTablesRows<FFortLootTierData>(UsedLootTierTables, &Rows, [](FName, FFortLootTierData* Row) -> bool { return Row != nullptr; });

    for (auto& [RowName, Row] : Rows)
    {
        auto Group = Row->GetTierGroup().ToString();

        if (Group.contains("Treasure") || Group.contains("Ammo") || Group.contains("Chest") || Group.contains("Rare"))
            Groups[Group] += std::format(" [tier {} weight {:.3f}]", Row->GetLootTier(), Row->GetWeight());
    }

    for (auto& [Group, Text] : Groups)
        LOG_INFO(LogDev, "Loot: group {}:{}.", Group, Text.substr(0, 400));
}

std::vector<std::string> FindLootGroups(const std::string& Word)
{
    std::set<std::string> Groups;
    LOOTING_MAP_TYPE<FName, FFortLootTierData*> Rows;
    CollectDataTablesRows<FFortLootTierData>(UsedLootTierTables, &Rows, [](FName, FFortLootTierData* Row) -> bool { return Row != nullptr; });

    for (auto& [RowName, Row] : Rows)
    {
        if (auto Group = Row->GetTierGroup().ToString(); Group.contains(Word))
            Groups.insert(Group);
    }

    return { Groups.begin(), Groups.end() };
}

int PickContainerTier(FName TierGroupName)
{
    static std::map<std::string, std::vector<std::pair<float, int>>> Groups; // weight and tier of each row
    auto Name = TierGroupName.ToString();
    auto Found = Groups.find(Name);

    if (Found == Groups.end())
    {
        LOOTING_MAP_TYPE<FName, FFortLootTierData*> Rows;
        CollectDataTablesRows<FFortLootTierData>(UsedLootTierTables, &Rows, [&](FName, FFortLootTierData* Row) -> bool { return Row && Row->GetTierGroup() == TierGroupName; });
        Found = Groups.emplace(Name, std::vector<std::pair<float, int>>()).first;
        std::string Text;

        for (auto& [RowName, Row] : Rows)
        {
            Found->second.push_back({ Row->GetWeight(), Row->GetLootTier() });
            Text += std::format(" [{} tier {} weight {:.3f}]", RowName.ToString(), Row->GetLootTier(), Row->GetWeight());
        }

        LOG_INFO(LogDev, "Loot: tiers of {}:{}.", Name, Text);
    }

    float Total = 0.f;

    for (auto& Row : Found->second)
        Total += (std::max)(Row.first, 0.f);

    float Roll = (float)rand() / (RAND_MAX + 1.f) * Total;

    for (auto& Row : Found->second)
    {
        if (Row.first > 0.f && (Roll -= Row.first) < 0.f)
            return Row.second;
    }

    return 0;
}

std::vector<LootDrop> PickLootDrops(FName TierGroupName, int WorldLevel, int ForcedLootTier, bool bPrint, int recursive, bool bCombineDrops)
{
    std::vector<LootDrop> LootDrops;

    if (!TierGroupName.IsValid() 
        || (Fortnite_Version >= 23 && !HasNewLoot()) // These crashed at random. 23.30 and 26.x are on again.
        || recursive > 6)
        return LootDrops;

    // 12.00 had no loot at all: Reboot left it out without saying why. Try it, and if it crashes, do without it from then on.
    if (Fortnite_Version == 12.00)
    {
        static bool bInside = false, bBroken = false;

        if (bBroken)
            return LootDrops;

        if (!bInside)
        {
            auto Pick = [&]() { LootDrops = PickLootDrops(TierGroupName, WorldLevel, ForcedLootTier, bPrint, recursive, bCombineDrops); };
            void* Address = nullptr;
            bInside = true;

            if (!FishBots::RunGuarded([](void* Context) { (*(decltype(Pick)*)Context)(); }, &Pick, &Address))
            {
                bBroken = true;
                LOG_ERROR(LogLoot, "Loot: caught a crash at exe+0x{:x}, so there is no loot in this match.", __int64(Address) - __int64(GetModuleHandleW(0)));
            }

            bInside = false;
            return LootDrops;
        }
    }

    auto GameState = ((AFortGameModeAthena*)GetWorld()->GetGameMode())->GetGameStateAthena();
    static auto CurrentPlaylistDataOffset = GameState->GetOffset("CurrentPlaylistData", false);

    static std::vector<UDataTable*> LTDTables;
    static std::vector<UDataTable*> LPTables;

    static auto CompositeDataTableClass = FindObject<UClass>(L"/Script/Engine.CompositeDataTable");

    static int LastNum1 = 14915;

    auto CurrentPlaylist = CurrentPlaylistDataOffset == -1 && Fortnite_Version < 6 ? nullptr : GameState->GetCurrentPlaylist();

    if (LastNum1 != Globals::AmountOfListens)
    {
        LastNum1 = Globals::AmountOfListens;

        LTDTables.clear();
        LPTables.clear();

        bool bFoundPlaylistTable = false;

        if (CurrentPlaylist)
        {
            static auto LootTierDataOffset = CurrentPlaylist->GetOffset("LootTierData");
            auto& LootTierDataSoft = CurrentPlaylist->Get<TSoftObjectPtr<UDataTable>>(LootTierDataOffset);

            static auto LootPackagesOffset = CurrentPlaylist->GetOffset("LootPackages");
            auto& LootPackagesSoft = CurrentPlaylist->Get<TSoftObjectPtr<UDataTable>>(LootPackagesOffset);

            if (LootTierDataSoft.IsValid() && LootPackagesSoft.IsValid())
            {
                auto LootTierDataStr = LootTierDataSoft.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                auto LootPackagesStr = LootPackagesSoft.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                auto LootTierDataTableIsComposite = LootTierDataStr.contains("Composite");
                auto LootPackageTableIsComposite = LootPackagesStr.contains("Composite");

                UDataTable* StrongLootTierData = nullptr;
                UDataTable* StrongLootPackage = nullptr;

                if (!Addresses::LoadAsset)
                {
                    StrongLootTierData = LootTierDataSoft.Get(LootTierDataTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);
                    StrongLootPackage = LootPackagesSoft.Get(LootPackageTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);
                }
                else
                {
                    StrongLootTierData = (UDataTable*)Assets::LoadAsset(LootTierDataSoft.SoftObjectPtr.ObjectID.AssetPathName);
                    StrongLootPackage = (UDataTable*)Assets::LoadAsset(LootPackagesSoft.SoftObjectPtr.ObjectID.AssetPathName);
                }

                if (StrongLootTierData && StrongLootPackage)
                {
                    LTDTables.push_back(StrongLootTierData);
                    LPTables.push_back(StrongLootPackage);

                    bFoundPlaylistTable = true;
                }
            }
        }

        if (!bFoundPlaylistTable)
        {
            if (Addresses::LoadAsset)
            {
                LTDTables.push_back((UDataTable*)Assets::LoadAsset(UKismetStringLibrary::Conv_StringToName(L"/Game/Items/Datatables/AthenaLootTierData_Client.AthenaLootTierData_Client")));
                LPTables.push_back((UDataTable*)Assets::LoadAsset(UKismetStringLibrary::Conv_StringToName(L"/Game/Items/Datatables/AthenaLootPackages_Client.AthenaLootPackages_Client")));
            }
            else
            {
                LTDTables.push_back(LoadObject<UDataTable>(L"/Game/Items/Datatables/AthenaLootTierData_Client.AthenaLootTierData_Client"));
                LPTables.push_back(LoadObject<UDataTable>(L"/Game/Items/Datatables/AthenaLootPackages_Client.AthenaLootPackages_Client"));
            }
        }

        // LTDTables.push_back(LoadObject<UDataTable>(L"/Game/Athena/Playlists/Playground/AthenaLootTierData_Client.AthenaLootTierData_Client"));
        // LPTables.push_back(LoadObject<UDataTable>(L"/Game/Athena/Playlists/Playground/AthenaLootPackages_Client.AthenaLootPackages_Client"));

        static auto FortGameFeatureDataClass = FindObject<UClass>(L"/Script/FortniteGame.FortGameFeatureData");

        if (FortGameFeatureDataClass)
        {
            for (int i = 0; i < ChunkedObjects->Num(); ++i)
            {
                auto Item = ChunkedObjects->GetItemByIndex(i);
                auto Object = Item ? Item->Object : nullptr;

                if (!Object)
                    continue;

                // Skip objects the garbage collector is freeing (a join during the post-menu purge used to crash here).
                // Also skip objects that are still loading: their fields are not filled in yet.
                constexpr int32 DeadInternalFlags = int32(EInternalObjectFlags::Unreachable) | int32(EInternalObjectFlags::Garbage) | int32(EInternalObjectFlags::PendingKill)
                    | int32(EInternalObjectFlags::AsyncLoading) | int32(EInternalObjectFlags::PendingConstruction);
                constexpr int32 DeadObjectFlags = RF_BeginDestroyed | RF_FinishDestroyed | RF_NeedLoad | RF_NeedPostLoad | RF_NeedInitialization | RF_WillBeLoaded;

                if ((Item->Flags & DeadInternalFlags) || (Object->ObjectFlags & DeadObjectFlags))
                    continue;

                if (Object->IsA(FortGameFeatureDataClass))
                {
                    auto GameFeatureData = Object;
                    static auto DefaultLootTableDataOffset = GameFeatureData->GetOffset("DefaultLootTableData");

                    if (DefaultLootTableDataOffset != -1)
                    {
                        auto DefaultLootTableData = GameFeatureData->GetPtr<FFortGameFeatureLootTableData>(DefaultLootTableDataOffset);
                        // Our soft pointers are 8 bytes bigger than those of 26.30, so go by the game's own offset. (All of these came out empty.)
                        static int PackageDataOffset = FindOffsetStruct("/Script/FortniteGame.FortGameFeatureLootTableData", "LootPackageData", false);
                        auto& PackageData = PackageDataOffset > 0 ? *(TSoftObjectPtr<UDataTable>*)(__int64(DefaultLootTableData) + PackageDataOffset) : DefaultLootTableData->LootPackageData;

                        if (!IsNameIndexSane(DefaultLootTableData->LootTierData.SoftObjectPtr.ObjectID) || !IsNameIndexSane(PackageData.SoftObjectPtr.ObjectID))
                        {
                            LOG_WARN(LogDev, "Loot: skipping game feature #{} with unreadable table names.", i);
                            continue;
                        }

                        auto LootTierDataTableStr = DefaultLootTableData->LootTierData.SoftObjectPtr.ObjectID.AssetPathName.ToString();

                        auto LootTierDataTableIsComposite = LootTierDataTableStr.contains("Composite");
                        auto LootPackageTableStr = PackageData.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                        auto LootPackageTableIsComposite = LootPackageTableStr.contains("Composite");

                        if (HasNewLoot())
                            LOG_INFO(LogDev, "Loot: game feature {} has tables {} / {}", GameFeatureData->GetFullName(), DefaultLootTableData->LootTierData.SoftObjectPtr.ObjectID.GetPathString(), PackageData.SoftObjectPtr.ObjectID.GetPathString());

                        auto LootTierDataPtr = DefaultLootTableData->LootTierData.Get(LootTierDataTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);
                        auto LootPackagePtr = PackageData.Get(LootPackageTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);

                        if (LootPackagePtr)
                        {
                            LPTables.push_back(LootPackagePtr);
                        }

                        if (CurrentPlaylist && !AreNamesFourBytes() && HasPathAssetName()) // the map's items have another size there
                        {
                            static auto PlaylistOverrideLootTableDataOffset = GameFeatureData->GetOffset("PlaylistOverrideLootTableData");
                            auto& PlaylistOverrideLootTableData = GameFeatureData->Get<TMap<FGameplayTag, FFortGameFeatureLootTableData>>(PlaylistOverrideLootTableDataOffset);

                            static auto GameplayTagContainerOffset = CurrentPlaylist->GetOffset("GameplayTagContainer");
                            auto GameplayTagContainer = CurrentPlaylist->GetPtr<FGameplayTagContainer>(GameplayTagContainerOffset);

                            for (int i = 0; i < GameplayTagContainer->GameplayTags.Num(); ++i)
                            {
                                auto& Tag = GameplayTagContainer->GameplayTags.At(i);

                                for (auto& Value : PlaylistOverrideLootTableData)
                                {
                                    auto CurrentOverrideTag = Value.First;

                                    if (Tag.TagName == CurrentOverrideTag.TagName)
                                    {
                                        if (!IsNameIndexSane(Value.Second.LootPackageData.SoftObjectPtr.ObjectID) || !IsNameIndexSane(Value.Second.LootTierData.SoftObjectPtr.ObjectID))
                                            continue;

                                        auto OverrideLootPackageTableStr = Value.Second.LootPackageData.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                                        auto bOverrideIsComposite = OverrideLootPackageTableStr.contains("Composite");

                                        auto ptr = Value.Second.LootPackageData.Get(bOverrideIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);

                                        if (ptr)
                                        {
                                            /* if (bOverrideIsComposite)
                                            {
                                                static auto ParentTablesOffset = ptr->GetOffset("ParentTables");

                                                auto ParentTables = ptr->GetPtr<TArray<UDataTable*>>(ParentTablesOffset);

                                                for (int z = 0; z < ParentTables->size(); z++)
                                                {
                                                    auto ParentTable = ParentTables->At(z);

                                                    if (ParentTable)
                                                    {
                                                        LPTables.push_back(ParentTable);
                                                    }
                                                }
                                            } */

                                            LPTables.push_back(ptr);
                                        }
                                    }
                                }
                            }
                        }

                        if (LootTierDataPtr)
                        {
                            LTDTables.push_back(LootTierDataPtr);
                        }

                        if (CurrentPlaylist && !AreNamesFourBytes() && HasPathAssetName())
                        {
                            static auto PlaylistOverrideLootTableDataOffset = GameFeatureData->GetOffset("PlaylistOverrideLootTableData");
                            auto& PlaylistOverrideLootTableData = GameFeatureData->Get<TMap<FGameplayTag, FFortGameFeatureLootTableData>>(PlaylistOverrideLootTableDataOffset);

                            static auto GameplayTagContainerOffset = CurrentPlaylist->GetOffset("GameplayTagContainer");
                            auto GameplayTagContainer = CurrentPlaylist->GetPtr<FGameplayTagContainer>(GameplayTagContainerOffset);

                            for (int i = 0; i < GameplayTagContainer->GameplayTags.Num(); ++i)
                            {
                                auto& Tag = GameplayTagContainer->GameplayTags.At(i);

                                for (auto& Value : PlaylistOverrideLootTableData)
                                {
                                    auto CurrentOverrideTag = Value.First;

                                    if (Tag.TagName == CurrentOverrideTag.TagName)
                                    {
                                        if (!IsNameIndexSane(Value.Second.LootPackageData.SoftObjectPtr.ObjectID) || !IsNameIndexSane(Value.Second.LootTierData.SoftObjectPtr.ObjectID))
                                            continue;

                                        auto OverrideLootTierDataStr = Value.Second.LootTierData.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                                        auto bOverrideIsComposite = OverrideLootTierDataStr.contains("Composite");

                                        auto ptr = Value.Second.LootTierData.Get(bOverrideIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);

                                        if (ptr)
                                        {
                                            /* if (bOverrideIsComposite)
                                            {
                                                static auto ParentTablesOffset = ptr->GetOffset("ParentTables");

                                                auto ParentTables = ptr->GetPtr<TArray<UDataTable*>>(ParentTablesOffset);

                                                for (int z = 0; z < ParentTables->size(); z++)
                                                {
                                                    auto ParentTable = ParentTables->At(z);

                                                    if (ParentTable)
                                                    {
                                                        LTDTables.push_back(ParentTable);
                                                    }
                                                }
                                            } */

                                            LTDTables.push_back(ptr);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 26.x builds the weapon loot packages at runtime ("PLAYLIST: Using default Ranged Weapons" ... pkg
        // 'WorldList.AthenaLoot.Weapon.*') into tables no game feature points at, so chests never rolled a gun.
        // Add every loot package table that holds WorldList weapon rows.
        if (HasNewLoot() && ChunkedObjects)
        {
            static int RowStructOffset = FindOffsetStruct("/Script/Engine.DataTable", "RowStruct");
            int PackageTablesSeen = 0;

            for (int i = 0; i < ChunkedObjects->Num(); ++i)
            {
                auto Item = ChunkedObjects->GetItemByIndex(i);
                auto Object = Item ? Item->Object : nullptr;

                if (!Object || (Item->Flags & (int32(EInternalObjectFlags::Unreachable) | int32(EInternalObjectFlags::Garbage) | int32(EInternalObjectFlags::AsyncLoading)))
                    || (Object->ObjectFlags & (RF_ClassDefaultObject | RF_BeginDestroyed | RF_NeedLoad | RF_NeedPostLoad)) || !Object->IsA(UDataTable::StaticClass()))
                    continue;

                auto RowStruct = Object->Get<UObject*>(RowStructOffset);

                if (!RowStruct || RowStruct->GetName() != "FortLootPackageData")
                    continue;

                PackageTablesSeen++;
                auto Table = (UDataTable*)Object;

                // Only the battle royale tables: other modes (SolidGold, BattleLab, Rumble, Comp...) have their own.
                if (std::find(LPTables.begin(), LPTables.end(), Table) != LPTables.end() )
                    continue;

                {
                    auto TableName = Table->GetName();
                    bool bOtherMode = false;

                    for (auto Bad : { "SolidGold", "BattleLab", "Rumble", "_Comp", "Override", "Creative", "Playground", "Juno", "Sparks", "Delmar" })
                    {
                        if (TableName.find(Bad) != std::string::npos)
                            bOtherMode = true;
                    }

                    if (bOtherMode)
                        continue;
                }

                int WeaponRows = 0;

                for (auto& Pair : Table->GetRowMap<FFortLootPackageData>())
                {
                    if (Pair.Value() && Pair.Value()->GetLootPackageID().ToString().starts_with("WorldList.AthenaLoot.Weapon"))
                        WeaponRows++;
                }

                if (WeaponRows > 0)
                {
                    LPTables.push_back(Table);
                    LOG_INFO(LogDev, "Loot: added runtime weapon table {} ({} weapon rows).", Table->GetFullName(), WeaponRows);
                }
            }

            LOG_INFO(LogDev, "Loot: {} loot package tables in memory.", PackageTablesSeen);
        }

        for (int i = 0; i < LTDTables.size(); ++i)
        {
            auto& Table = LTDTables.at(i);

            if (!Table->IsValidLowLevel())
            {
                continue;
            }

            Table->AddToRoot();
            LOG_INFO(LogDev, "[{}] LTD {}", i, Table->GetFullName());
        }

        for (int i = 0; i < LPTables.size(); ++i)
        {
            auto& Table = LPTables.at(i);

            if (!Table->IsValidLowLevel())
            {
                continue;
            }

            Table->AddToRoot();
            LOG_INFO(LogDev, "[{}] LP {}", i, Table->GetFullName());
        }
    }

    if (!Addresses::LoadAsset)
    {
        if (Fortnite_Version <= 6 
            || std::floor(Fortnite_Version) == 9
            || Fortnite_Version == 10.00 // the tables unload!
            // || Fortnite_Version >= 22
            )
        {
            LTDTables.clear();
            LPTables.clear();

            bool bFoundPlaylistTable = false;

            if (CurrentPlaylist)
            {
                static auto LootTierDataOffset = CurrentPlaylist->GetOffset("LootTierData");
                auto& LootTierDataSoft = CurrentPlaylist->Get<TSoftObjectPtr<UDataTable>>(LootTierDataOffset);

                static auto LootPackagesOffset = CurrentPlaylist->GetOffset("LootPackages");
                auto& LootPackagesSoft = CurrentPlaylist->Get<TSoftObjectPtr<UDataTable>>(LootPackagesOffset);

                if (LootTierDataSoft.IsValid() && LootPackagesSoft.IsValid())
                {
                    auto LootTierDataStr = LootTierDataSoft.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                    auto LootPackagesStr = LootPackagesSoft.SoftObjectPtr.ObjectID.AssetPathName.ToString();
                    auto LootTierDataTableIsComposite = LootTierDataStr.contains("Composite");
                    auto LootPackageTableIsComposite = LootPackagesStr.contains("Composite");

                    UDataTable* StrongLootTierData = nullptr;
                    UDataTable* StrongLootPackage = nullptr;

                    StrongLootTierData = LootTierDataSoft.Get(LootTierDataTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);
                    StrongLootPackage = LootPackagesSoft.Get(LootPackageTableIsComposite ? CompositeDataTableClass : UDataTable::StaticClass(), true);

                    if (StrongLootTierData && StrongLootPackage)
                    {
                        LTDTables.push_back(StrongLootTierData);
                        LPTables.push_back(StrongLootPackage);

                        bFoundPlaylistTable = true;
                    }
                }
            }

            if (!bFoundPlaylistTable)
            {
                LTDTables.push_back(LoadObject<UDataTable>(L"/Game/Items/Datatables/AthenaLootTierData_Client.AthenaLootTierData_Client"));
                LPTables.push_back(LoadObject<UDataTable>(L"/Game/Items/Datatables/AthenaLootPackages_Client.AthenaLootPackages_Client"));
            }
        }

    }

    static bool bLoggedTables = false;

    if (!bLoggedTables && HasNewLoot())
    {
        bLoggedTables = true;
        LOG_INFO(LogDev, "Loot: {} tier data tables, {} loot package tables.", LTDTables.size(), LPTables.size());
    }

    if (LTDTables.size() <= 0 || LPTables.size() <= 0)
    {
        LOG_WARN(LogLoot, "Empty tables! ({} {})", LTDTables.size(), LPTables.size());
        return LootDrops;
    }

    if (HasNewLoot())
        Ammo26::LootGroup = TierGroupName.ToString();

    FName LootTierRowName;
    auto ChosenRowLootTierData = PickLootTierData(LTDTables, TierGroupName, ForcedLootTier, &LootTierRowName);

    if (!ChosenRowLootTierData)
    {
        LOG_INFO(LogLoot, "Failed to find LootTierData row for {} with loot tier {}", TierGroupName.ToString(), ForcedLootTier);
        return LootDrops;
    }
    else if (bPrint)
    {
        LOG_INFO(LogLoot, "Picked loot tier data row {}", LootTierRowName.ToString());
    }

    // auto ChosenLootPackageName = ChosenRowLootTierData->GetLootPackage().ToString();

    // if (ChosenLootPackageName.contains(".Empty")) { return PickLootDropsNew(TierGroupName, bPrint, ++recursive); }

    float NumLootPackageDrops = ChosenRowLootTierData->GetNumLootPackageDrops();

    float NumberLootDrops = 0;

    if (NumLootPackageDrops > 0)
    {
        if (NumLootPackageDrops < 1)
        {
            NumberLootDrops = 1;
        }
        else
        {
            NumberLootDrops = (int)(float)((float)(NumLootPackageDrops + NumLootPackageDrops) - 0.5f) >> 1;
            float v20 = NumLootPackageDrops - NumberLootDrops;
            if (v20 > 0.0000099999997f)
            {
                NumberLootDrops += v20 >= (rand() * 0.000030518509f);
            }
        }
    }

    float AmountOfLootPackageDrops = GetAmountOfLootPackagesToDrop(ChosenRowLootTierData, NumberLootDrops);

    if (bPrint)
    {
        LOG_INFO(LogLoot, "It wants {} drops ({} in the row) of package {}, from {} categories; {} tier tables, {} package tables.", AmountOfLootPackageDrops, NumLootPackageDrops,
            ChosenRowLootTierData->GetLootPackage().ToString(), ChosenRowLootTierData->GetLootPackageCategoryMinArray().Num(), LTDTables.size(), LPTables.size());
    }

    LootDrops.reserve(AmountOfLootPackageDrops);

    if (AmountOfLootPackageDrops > 0)
    {
        for (int i = 0; i < AmountOfLootPackageDrops; ++i)
        {
            if (i >= ChosenRowLootTierData->GetLootPackageCategoryMinArray().Num())
                break;

            for (int j = 0; j < ChosenRowLootTierData->GetLootPackageCategoryMinArray().at(i); ++j)
            {
                if (ChosenRowLootTierData->GetLootPackageCategoryMinArray().at(i) < 1)
                    break;

                int LootPackageCategory = i;

                PickLootDropsFromLootPackage(LPTables, ChosenRowLootTierData->GetLootPackage(), &LootDrops, LootPackageCategory, WorldLevel, bPrint);
            }
        }
    }

    // The categories' minimums are only part of it: the rest, up to NumLootPackageDrops, is picked by the categories' weights.
    // (Only 26.x, the older builds' loot was never checked for this.)
    // Also when the minimums gave nothing on 11.00 to 19.40: 11.50's apples and mushrooms have none (27 places, all empty, 30 December).
    if (HasNewLoot() || HasOldLootFixes() && LootDrops.empty())
    {
        auto& Mins = ChosenRowLootTierData->GetLootPackageCategoryMinArray();
        auto& Maxs = ChosenRowLootTierData->GetLootPackageCategoryMaxArray();
        auto& Weights = ChosenRowLootTierData->GetLootPackageCategoryWeightArray();
        std::vector<int> Given;
        int NumGiven = 0;
        bool bSameLength = Mins.Num() == Maxs.Num() && Mins.Num() == Weights.Num();

        for (int i = 0; bSameLength && i < Mins.Num(); ++i)
        {
            Given.push_back((std::max)(Mins.at(i), 0));
            NumGiven += Given.back();
        }

        int NumFromMins = NumGiven;

        while (NumGiven < NumberLootDrops && NumGiven < 20)
        {
            int Sum = 0;

            for (int i = 0; i < (int)Given.size(); ++i)
                Sum += Weights.at(i) > 0 && (Maxs.at(i) < 0 || Given[i] < Maxs.at(i)) ? Weights.at(i) : 0;

            if (Sum <= 0)
                break;

            int Roll = rand() % Sum;

            for (int i = 0; i < (int)Given.size(); ++i)
            {
                if (Weights.at(i) <= 0 || Maxs.at(i) >= 0 && Given[i] >= Maxs.at(i) || (Roll -= Weights.at(i)) >= 0)
                    continue;

                PickLootDropsFromLootPackage(LPTables, ChosenRowLootTierData->GetLootPackage(), &LootDrops, i, WorldLevel, bPrint);
                ++Given[i];
                break;
            }

            ++NumGiven;
        }

        static std::set<std::string> Logged;

        if (Logged.size() < 40 && Logged.insert(LootTierRowName.ToString()).second)
        {
            std::string Categories;

            for (int i = 0; i < (int)Given.size(); ++i)
                Categories += std::format(" [min {} max {} weight {}]", Mins.at(i), Maxs.at(i), Weights.at(i));

            LOG_INFO(LogDev, "Loot: tier row {} of {} wants {:.2f} drops, {} from the minimums, {} in all:{}.", LootTierRowName.ToString(), TierGroupName.ToString(),
                NumLootPackageDrops, NumFromMins, NumGiven, Categories);
        }
    }

    // Season OG has no gold bars, but its chest loot still lists them (FISH, 27 December).
    if (std::abs(Fortnite_Version - 27.11) < 0.001)
    {
        static auto GoldBars = FindObject<UFortItemDefinition>(L"/Game/Items/ResourcePickups/Athena_WadsItemData.Athena_WadsItemData");

        if (!GoldBars) // loaded later than the first loot
            GoldBars = FindObject<UFortItemDefinition>(L"/Game/Items/ResourcePickups/Athena_WadsItemData.Athena_WadsItemData");

        std::erase_if(LootDrops, [&](LootDrop& Drop) {
            if (!GoldBars || !Drop.ItemEntry || (UObject*)Drop.ItemEntry->GetItemDefinition() != (UObject*)GoldBars)
                return false;

            FFortItemEntry::FreeItemEntry(Drop.ItemEntry);
            return true;
        });
    }

    return LootDrops;
}