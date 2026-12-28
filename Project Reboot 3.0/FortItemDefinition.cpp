#include "FortItemDefinition.h"
#include "CurveTable.h"
#include "DataTable.h"
#include "DataTableFunctionLibrary.h"
#include "oldbuilds.h"

UFortItem* UFortItemDefinition::CreateTemporaryItemInstanceBP(int Count, int Level)
{
	static auto CreateTemporaryItemInstanceBPFunction = FindObject<UFunction>(L"/Script/FortniteGame.FortItemDefinition.CreateTemporaryItemInstanceBP");
	struct { int Count; int Level; UFortItem* ReturnValue; } CreateTemporaryItemInstanceBP_Params{ Count, Level };

	ProcessEvent(CreateTemporaryItemInstanceBPFunction, &CreateTemporaryItemInstanceBP_Params);

	return CreateTemporaryItemInstanceBP_Params.ReturnValue;
}

float UFortItemDefinition::GetMaxStackSize()
{
	static auto MaxStackSizeOffset = this->GetOffset("MaxStackSize");

	// Still a whole number on 12.00. Read as a float it was 0, and loot was split into stacks of 0 without end (28 December).
	static bool bIsScalableFloat = Fortnite_Version >= 12 && (Fortnite_Version >= 13 || OldBuilds::KindOf(this->GetProperty("MaxStackSize")) != "IntProperty");

	if (!bIsScalableFloat)
		return Get<int>(MaxStackSizeOffset);

    struct FScalableFloat
    {
    public:
        float                                        Value;                                             // 0x0(0x4)(Edit, BlueprintVisible, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
        uint8                                        Pad_3BF0[0x4];                                     // Fixing Size After Last Property  [ Dumper-7 ]
        FCurveTableRowHandle                  Curve;                                             // 0x8(0x10)(Edit, BlueprintVisible, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
    };

    // 26.x: item definitions point at their own curve tables, not always AthenaGameData. Looking the row up there found
    // nothing and made every max stack 1, so loot was split into single items and never merged.
    if (HasNewLoot())
    {
        auto& Scalable = Get<FScalableFloat>(MaxStackSizeOffset);
        float Result = Scalable.Value;
        bool bHasRow = Scalable.Curve.CurveTable && Scalable.Curve.RowName.ComparisonIndex.Value != 0;

        if (bHasRow)
        {
            EEvaluateCurveTableResult Found{};
            float Curve = UDataTableFunctionLibrary::EvaluateCurveTableRow(Scalable.Curve.CurveTable, Scalable.Curve.RowName, 0.f, FString(), &Found);

            if (Curve > 0.f)
                Result = Scalable.Value * Curve; // what FScalableFloat does
        }

        // Wood, stone and metal were capped at 500 from 24.40 on; the item's own number is still 999.
        if (Fortnite_Version > 24.399 && Fortnite_Version < 27 && Result > 500.f)
        {
            auto Name = GetName();

            if (Name == "WoodItemData" || Name == "StoneItemData" || Name == "MetalItemData")
                Result = 500.f;
        }

        static int Logged = 0;

        if (Logged++ < 30)
            LOG_INFO(LogDev, "Max stack of {}: {} (value {}, table {}, row {}).", GetName(), Result, Scalable.Value,
                Scalable.Curve.CurveTable ? ((UObject*)Scalable.Curve.CurveTable)->GetName() : "none", bHasRow ? Scalable.Curve.RowName.ToString() : "none");

        return Result >= 1.f ? Result : 1.f;
    }

    static auto AthenaGameData = FindObject<UDataTable>("/Game/Athena/Balance/DataTables/AthenaGameData.AthenaGameData");

    auto& ScalableFloat = Get<FScalableFloat>(MaxStackSizeOffset);
    auto& RowMap = AthenaGameData->GetRowMap();

    if (ScalableFloat.Curve.RowName.ComparisonIndex.Value == 0)
        return ScalableFloat.Value;

	FSimpleCurve* Curve = nullptr;

	for (auto& Pair : RowMap)
	{
		if (Pair.Key() == ScalableFloat.Curve.RowName)
		{
			Curve = (FSimpleCurve*)Pair.Value();
			break;
		}
	}

	if (!Curve)
		return 1;

    return Curve->GetKeys().at(0).Value;
}