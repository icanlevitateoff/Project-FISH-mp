#pragma once

#include "BuildingSMActor.h"
#include "FortPawn.h"

class ABuildingContainer : public ABuildingSMActor
{
public:
	bool ShouldDestroyOnSearch()
	{
		static auto bDestroyContainerOnSearchOffset = GetOffset("bDestroyContainerOnSearch");
		static auto bDestroyContainerOnSearchFieldMask = GetFieldMask(GetProperty("bDestroyContainerOnSearch"));
		return this->ReadBitfieldValue(bDestroyContainerOnSearchOffset, bDestroyContainerOnSearchFieldMask);
	}

	FName& GetSearchLootTierGroup()
	{
		static auto SearchLootTierGroupOffset = this->GetOffset("SearchLootTierGroup");
		return Get<FName>(SearchLootTierGroupOffset);
	}

	bool IsAlreadySearched()
	{
		static auto bAlreadySearchedOffset = this->GetOffset("bAlreadySearched");
		static auto bAlreadySearchedFieldMask = GetFieldMask(this->GetProperty("bAlreadySearched"));
		return this->ReadBitfieldValue(bAlreadySearchedOffset, bAlreadySearchedFieldMask);
	}

	FVector/*&*/ GetLootSpawnLocation_Athena()
	{
		static auto LootSpawnLocation_AthenaOffset = this->GetOffset("LootSpawnLocation_Athena", false);

		if (LootSpawnLocation_AthenaOffset == -1)
		{
			static auto LootSpawnLocationOffset = this->GetOffset("LootSpawnLocation", false);
			// return this->Get<FVector>(LootSpawnLocationOffset);
			return FVector();
		}

#ifdef ABOVE_S20
		// On 26.x this offset is a small local offset stored as three floats, not FVector's doubles. Pick whichever
		// reading is sane (a few metres at most); otherwise spawn at the actor itself.
		auto Base = (uint8*)this + LootSpawnLocation_AthenaOffset;
		auto Sane = [](double V) { return V == V && V > -5000 && V < 5000; };
		auto D = (double*)Base;

		if (Sane(D[0]) && Sane(D[1]) && Sane(D[2]))
			return FVector(D[0], D[1], D[2]);

		auto F = (float*)Base;

		if (Sane(F[0]) && Sane(F[1]) && Sane(F[2]))
			return FVector(F[0], F[1], F[2]);

		return FVector(0, 0, 50);
#else
		return this->Get<FVector>(LootSpawnLocation_AthenaOffset);
#endif
	}

	void SetAlreadySearched(bool bNewValue, bool bOnRep = true)
	{
		static auto bAlreadySearchedOffset = this->GetOffset("bAlreadySearched");
		static auto bAlreadySearchedFieldMask = GetFieldMask(this->GetProperty("bAlreadySearched"));
		this->SetBitfieldValue(bAlreadySearchedOffset, bAlreadySearchedFieldMask, bNewValue);

		if (bOnRep)
		{
			static auto OnRep_bAlreadySearchedFn = FindObject<UFunction>(L"/Script/FortniteGame.BuildingContainer.OnRep_bAlreadySearched");
			this->ProcessEvent(OnRep_bAlreadySearchedFn);
		}
	}

	FVector& GetLootSpawnLocation()
	{
		static auto LootSpawnLocationOffset = GetOffset("LootSpawnLocation");
		return Get<FVector>(LootSpawnLocationOffset);
	}

	float& GetLootNoiseRange()
	{
		static auto LootNoiseRangeOffset = GetOffset("LootNoiseRange");
		return Get<float>(LootNoiseRangeOffset);
	}

	void BounceContainer()
	{
		static auto BounceContainerFn = FindObject<UFunction>("/Script/FortniteGame.BuildingContainer.BounceContainer");
		this->ProcessEvent(BounceContainerFn);
	}

	bool SpawnLoot(AFortPawn* Pawn); // Pawn is null when nobody opened or broke it.

	static UClass* StaticClass()
	{
		static auto Class = FindObject<UClass>("/Script/FortniteGame.BuildingContainer");
		return Class;
	}
};