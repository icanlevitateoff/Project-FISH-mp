#pragma once

// 26.x pickups: the item is given as soon as the player picks it up, and the pickup actor is removed a moment later
// so the client can play the fly-to-player animation first.

#include "FortPickup.h"
#include "UObjectArray.h"
#include "GameplayStatics.h"
#include "log.h"
#include <vector>

namespace Pickup26
{
	using SetPickupTargetFn = void(__fastcall*)(AFortPickup*, AActor*, float, const FVector*, bool);

	// SEH-guarded call of the game's AFortPickup::SetPickupTarget. Nothing with a destructor may live in this frame.
	inline bool TryCall(SetPickupTargetFn Fn, AFortPickup* Pickup, AActor* Pawn, float FlyTime, const FVector* Direction)
	{
		__try
		{
			Fn(Pickup, Pawn, FlyTime, Direction, true);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	struct FPending
	{
		AFortPickup* Pickup;
		int32 Index;
		float Time;
		float Delay = 0.5f;
	};

	// 26.x, and any 5.x build where the function that ends a pickup's flight wasn't found: there nothing gives the item, so we do.
	inline bool IsOn()
	{
		return Fortnite_Version >= 26 || Engine_Version >= 500 && !AFortPickup::CompletePickupAnimationOriginal;
	}

	// The item the client wants to give away for a pickup, while its request is handled. All zero: it didn't say.
	inline FGuid RequestedSwap{};

	inline std::vector<FPending> Pending;
	inline std::vector<FPending> Given;

	inline bool StillAlive(const FPending& P);

	inline void MarkGiven(AFortPickup* Pickup)
	{
		Given.push_back({ Pickup, Pickup->InternalIndex, 0.f, 0.f });
	}

	inline bool WasGiven(AFortPickup* Pickup)
	{
		for (size_t i = 0; i < Given.size();)
		{
			if (!StillAlive(Given[i]))
			{
				Given.erase(Given.begin() + i);
				continue;
			}

			if (Given[i].Pickup == Pickup)
				return true;

			++i;
		}

		return false;
	}

	inline bool StillAlive(const FPending& P)
	{
		auto Object = ChunkedObjects ? ChunkedObjects->GetObjectByIndex(P.Index) : nullptr;
		return Object == (UObject*)P.Pickup && !P.Pickup->IsActorBeingDestroyed();
	}

	inline void DestroyLater(AFortPickup* Pickup, float Delay = 0.5f)
	{
		Pending.push_back({ Pickup, Pickup->InternalIndex, UGameplayStatics::GetTimeSeconds(GetWorld()), Delay });
	}

	inline std::vector<FPending> Flying;

	// The game's flight was started; if the pickup hasn't been given by Delay from now, give it ourselves.
	inline void GiveLater(AFortPickup* Pickup, float Delay)
	{
		Flying.push_back({ Pickup, Pickup->InternalIndex, UGameplayStatics::GetTimeSeconds(GetWorld()), Delay });
	}

	// Called about once a second.
	inline void Tick()
	{
		float Now = UGameplayStatics::GetTimeSeconds(GetWorld());

		for (size_t i = 0; i < Flying.size();)
		{
			auto P = Flying[i];

			if (!StillAlive(P) || WasGiven(P.Pickup))
			{
				Flying.erase(Flying.begin() + i);
				continue;
			}

			if (Now - P.Time >= P.Delay)
			{
				Flying.erase(Flying.begin() + i);
				LOG_INFO(LogDev, "Pickup: {} never finished its flight, giving it now.", P.Pickup->GetName());
				AFortPickup::CompletePickupAnimationHook(P.Pickup);
				MarkGiven(P.Pickup);
				DestroyLater(P.Pickup, 0.3f);
				continue;
			}

			++i;
		}

		for (size_t i = 0; i < Pending.size();)
		{
			auto& P = Pending[i];

			if (!StillAlive(P))
			{
				Pending.erase(Pending.begin() + i);
				continue;
			}

			if (Now - P.Time >= P.Delay)
			{
				auto Pickup = P.Pickup;
				Pending.erase(Pending.begin() + i);
				Pickup->K2_DestroyActor();
				continue;
			}

			++i;
		}
	}

	// 26.x ticks this from aircraft26.h.
	inline void TickOldBuilds()
	{
		static ULONGLONG Next = 0;

		if (Fortnite_Version >= 26 || !IsOn() || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 250;
		Tick();
	}
}
