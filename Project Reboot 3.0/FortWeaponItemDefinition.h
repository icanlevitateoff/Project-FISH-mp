#pragma once

#include "FortWorldItemDefinition.h"

class UFortWeaponItemDefinition : public UFortWorldItemDefinition
{
public:
	int GetClipSize();
	void* GetStatsRow(); // Its row in the weapon stats table, or null.
	UFortWorldItemDefinition* GetAmmoData();

	static UClass* StaticClass();
};