#pragma once

// 11.50: chests give loot on the server that players don't see (28 December). Follows the pickups of a chest for some seconds and logs
// where they are and which of them each player was sent. Filled by BuildingContainer.cpp, looked at in NetDriver.cpp.

#include <windows.h>
#include <vector>
#include "Actor.h"

namespace LootWatch11
{
	struct FItem
	{
		AActor* Pickup;
		int Index;
		ULONGLONG Since;
		int Looks = 0;
	};

	inline std::vector<FItem> Items;
	inline int Added = 0;

	inline void Add(AActor* Pickup)
	{
		if (Pickup && Added++ < 40)
			Items.push_back({ Pickup, Pickup->InternalIndex, GetTickCount64() });
	}
}
