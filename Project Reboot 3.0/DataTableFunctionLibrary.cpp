#include "DataTableFunctionLibrary.h"

#include "reboot.h"

float UDataTableFunctionLibrary::EvaluateCurveTableRow(UCurveTable* CurveTable, FName RowName, float InXY,
	const FString& ContextString, EEvaluateCurveTableResult* OutResult)
{
	static auto fn = FindObject<UFunction>(L"/Script/Engine.DataTableFunctionLibrary.EvaluateCurveTableRow");

	if (!fn)
		return 0.f;

	// Parameters by name: the layout differs between engine versions (UE5 added/reordered parameters).
	static const std::string Path = "/Script/Engine.DataTableFunctionLibrary.EvaluateCurveTableRow";
	static int CurveTableOffset = FindOffsetStruct(Path, "CurveTable", false);
	static int RowNameOffset = FindOffsetStruct(Path, "RowName", false);
	static int InXYOffset = FindOffsetStruct(Path, "InXY", false);
	static int OutResultOffset = FindOffsetStruct(Path, "OutResult", false);
	static int OutXYOffset = FindOffsetStruct(Path, "OutXY", false);
	static int ContextStringOffset = FindOffsetStruct(Path, "ContextString", false);

	std::vector<uint8> Params(((UStruct*)fn)->GetPropertiesSize() + 16, 0);

	if (CurveTableOffset != -1) *(UCurveTable**)(Params.data() + CurveTableOffset) = CurveTable;
	if (RowNameOffset != -1) *(FName*)(Params.data() + RowNameOffset) = RowName;
	if (InXYOffset != -1) *(float*)(Params.data() + InXYOffset) = InXY;
	if (ContextStringOffset != -1) memcpy(Params.data() + ContextStringOffset, &ContextString, sizeof(FString)); // borrowed, not freed

	static auto DefaultClass = StaticClass();
	DefaultClass->ProcessEvent(fn, Params.data());

	if (OutResult && OutResultOffset != -1)
		*OutResult = *(EEvaluateCurveTableResult*)(Params.data() + OutResultOffset);

	return OutXYOffset != -1 ? *(float*)(Params.data() + OutXYOffset) : 0.f;
}

float UDataTableFunctionLibrary::EvaluateScalableFloat(const void* ScalableFloat, bool* bOutRowFound, float Level)
{
	float Value = *(float*)ScalableFloat;
	auto Curve = (FCurveTableRowHandle*)(__int64(ScalableFloat) + 8);

	if (bOutRowFound)
		*bOutRowFound = false;

	if (!Curve->CurveTable || Curve->RowName.ComparisonIndex.Value == 0)
		return Value;

	EEvaluateCurveTableResult Result = EEvaluateCurveTableResult::RowNotFound;
	float Row = EvaluateCurveTableRow(Curve->CurveTable, Curve->RowName, Level, FString(), &Result);

	if (Result != EEvaluateCurveTableResult::RowFound)
		return 0.f;

	if (bOutRowFound)
		*bOutRowFound = true;

	return Value * Row;
}

UClass* UDataTableFunctionLibrary::StaticClass()
{
	static auto Class = FindObject<UClass>(L"/Script/Engine.DataTableFunctionLibrary");
	return Class;
}