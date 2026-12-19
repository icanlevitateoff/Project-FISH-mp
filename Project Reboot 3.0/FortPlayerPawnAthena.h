#pragma once

#include "FortPlayerPawn.h"

class AFortPlayerPawnAthena : public AFortPlayerPawn
{
public:
	static inline void (*OnCapsuleBeginOverlapOriginal)(UObject* Context, FFrame* Stack, void* Ret);

	uint8* GetDBNORevivalStacking() // nullptr on builds without it (26.x)
	{
		static auto DBNORevivalStackingOffset = GetOffset("DBNORevivalStacking", false);
		return DBNORevivalStackingOffset == -1 ? nullptr : GetPtr<uint8>(DBNORevivalStackingOffset);
	}

	static void OnCapsuleBeginOverlapHook(UObject* Context, FFrame* Stack, void* Ret);
};