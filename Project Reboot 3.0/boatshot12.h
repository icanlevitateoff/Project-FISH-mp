#pragma once

// 11.00 to 19.40: a boat's cannon shot blew up on the boat itself (12.61, 28 December). The shot is a projectile that has to be told which
// actors it flies through, so it gets the vehicle its shooter sits in. The kind of projectile gets the game's own switches for that too,
// which reach the next shot from its first moment. Log lines start with "Vehicle shot:".

#include "reboot.h"
#include "Actor.h"
#include "ai26.h"
#include "fishbots.h"
#include "FortPlayerController.h"
#include "FortPlayerPawn.h"
#include "FortWeapon.h"
#include "NetDriver.h"
#include "oldbuilds.h"
#include <format>
#include <map>
#include <string>
#include <vector>

namespace BoatShot12
{
	struct FRider { AFortPlayerPawn* Pawn; AActor* Vehicle; AActor* Weapon; };
	inline std::map<AActor*, int> Seen; // projectile and its object index

	inline UObject* ReadObject(UObject* Object, const char* Field)
	{
		int Offset = Object ? Object->GetOffset(Field, false) : -1;
		return Offset != -1 ? Object->Get<UObject*>(Offset) : nullptr;
	}

	inline void Ignore(AActor* Mover, AActor* Other)
	{
		static FishBots::FnCall Call("/Script/Engine.PrimitiveComponent.IgnoreActorWhenMoving");
		static auto PrimitiveClass = FindObject<UClass>(L"/Script/Engine.PrimitiveComponent");
		auto Root = ReadObject(Mover, "RootComponent");

		if (Root && Call.IsValid() && PrimitiveClass && Root->IsA(PrimitiveClass))
			Call.Reset().Set<UObject*>("Actor", Other).Set("bShouldIgnore", true).Call(Root);
	}

	inline std::string SetSwitches(UObject* Object)
	{
		std::string Text;

		for (auto Name : { "bIgnoreVehicleAndAttachedActors", "bIgnoreInstigatorCollision", "bIgnoreOwningActor", "bIgnoreActorsAttachedToFiringPawn" })
		{
			if (AI26::SetBit(Object, Name, true))
				Text += std::string(" ") + Name;
		}

		return Text;
	}

	inline void TickUnguarded(UNetDriver* Driver)
	{
		static auto ProjectileClass = FindObject<UClass>(L"/Script/FortniteGame.FortProjectileBase");
		std::vector<FRider> Riders;
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? Cast<AFortPlayerController>(Connections.at(i)->GetPlayerController()) : nullptr;
			auto Pawn = Controller ? Cast<AFortPlayerPawn>(Controller->GetPawn()) : nullptr;

			if (auto Vehicle = Pawn ? (AActor*)Pawn->GetVehicle() : nullptr)
				Riders.push_back({ Pawn, Vehicle, (AActor*)Pawn->GetCurrentWeapon() });
		}

		if (Riders.empty() || !ProjectileClass)
		{
			Seen.clear();
			return;
		}

		auto Projectiles = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ProjectileClass);

		for (int i = 0; i < Projectiles.Num(); ++i)
		{
			auto Projectile = Projectiles.at(i);

			if (!Projectile)
				continue;

			auto Known = Seen.find(Projectile);

			if (Known != Seen.end() && Known->second == Projectile->InternalIndex)
				continue;

			Seen[Projectile] = Projectile->InternalIndex;
			auto Instigator = ReadObject(Projectile, "Instigator");
			auto Owner = Projectile->GetOwner();

			for (auto& Rider : Riders)
			{
				if (Instigator != Rider.Pawn && Owner != Rider.Pawn && Owner != Rider.Vehicle && (!Owner || Owner != Rider.Weapon))
					continue;

				Ignore(Projectile, Rider.Vehicle);
				Ignore(Projectile, Rider.Pawn);
				Ignore(Rider.Vehicle, Projectile);
				auto Text = SetSwitches(Projectile);
				SetSwitches(Projectile->ClassPrivate->CreateDefaultObject());
				static FLogBudget Budget{ 5 };

				if (Budget.Take())
				{
					LOG_INFO(LogDev, "Vehicle shot: {} (instigator {}, owner {}) from {}, {:.0f} from its middle; flies through it now. Switches:{}.", Projectile->GetName(), Instigator ? Instigator->GetName() : "none",
						Owner ? Owner->GetName() : "none", Rider.Vehicle->GetName(), FishBots::Dist3D(Projectile->GetActorLocation(), Rider.Vehicle->GetActorLocation()), Text.empty() ? " none" : Text);
				}

				OldBuilds::DumpFields(Projectile->ClassPrivate, { "Ignore", "Collision" });

				if (Rider.Weapon)
					OldBuilds::DumpFields(Rider.Weapon->ClassPrivate, { "Ignore", "rojectile" });

				break;
			}
		}

		Projectiles.Free();
	}

	inline void Tick(UNetDriver* Driver)
	{
		static bool bFailed = false;
		void* Address = nullptr;

		if (bFailed || !Driver || Fortnite_Version < 11 || Fortnite_Version >= 20)
			return;

		if (!FishBots::RunGuarded([](void* Context) { TickUnguarded((UNetDriver*)Context); }, Driver, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "Vehicle shot: caught a crash at exe+0x{:x}; off until the server restarts.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
