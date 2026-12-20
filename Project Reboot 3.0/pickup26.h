#pragma once

// 26.x pickups: let the fly-to-player animation play and give the item when it lands (the game calls
// CompletePickupAnimation then). If it hasn't landed after a short while, give it right away instead.

#include "FortPickup.h"
#include "UObjectArray.h"
#include "GameplayStatics.h"
#include "log.h"
#include <vector>
#include <set>

namespace Pickup26
{
	struct FPending
	{
		AFortPickup* Pickup;
		int32 Index;
		float Time;
	};

	inline std::vector<FPending> Pending;
	inline std::set<AFortPickup*> Completed;

	inline bool StillAlive(const FPending& P)
	{
		auto Object = ChunkedObjects ? ChunkedObjects->GetObjectByIndex(P.Index) : nullptr;
		return Object == (UObject*)P.Pickup && !P.Pickup->IsActorBeingDestroyed();
	}

	inline void Add(AFortPickup* Pickup)
	{
		Completed.erase(Pickup);
		Pending.push_back({ Pickup, Pickup->InternalIndex, UGameplayStatics::GetTimeSeconds(GetWorld()) });
	}

	inline void MarkCompleted(AFortPickup* Pickup)
	{
		Completed.insert(Pickup);
	}

	// Called about once a second.
	inline void Tick()
	{
		float Now = UGameplayStatics::GetTimeSeconds(GetWorld());

		for (size_t i = 0; i < Pending.size();)
		{
			auto& P = Pending[i];

			if (Completed.count(P.Pickup) || !StillAlive(P))
			{
				Completed.erase(P.Pickup);
				Pending.erase(Pending.begin() + i);
				continue;
			}

			if (Now - P.Time >= 1.5f)
			{
				LOG_INFO(LogDev, "Pickup: animation didn't finish for {}, giving it now.", P.Pickup->GetName());
				auto Pickup = P.Pickup;
				Pending.erase(Pending.begin() + i);
				AFortPickup::CompletePickupAnimationHook(Pickup);
				Completed.erase(Pickup);
				Pickup->GetPickupLocationData()->GetPickupTarget() = nullptr; // A late landing won't give it twice.

				if (!Pickup->IsActorBeingDestroyed())
					Pickup->K2_DestroyActor();

				continue;
			}

			++i;
		}
	}
}
