#pragma once

// Builds before 11.00: mounted turrets shoot the floor they stand on (seen on 6.31). A shot skips the turret when the gun knows
// its turret, and probably the floor when the turret knows its floor. Fills in both if they're missing, and logs the aim. Used by
// the server and by the player's game, which traces its own shots.

#include "reboot.h"
#include "Class.h"
#include "FortAthenaVehicle.h"
#include "FortPlayerPawn.h"
#include "FortWeapon.h"
#include "GameplayStatics.h"
#include <format>
#include <map>
#include <string>

namespace MountedTurret
{
	// Null if the object has no such property, or if it isn't a plain pointer to an object.
	inline UObject** GetPointer(UObject* Object, const std::string& Name)
	{
		auto Property = Object ? (UObject*)Object->GetProperty(Name, false) : nullptr;

		if (!Property || !Property->ClassPrivate || Property->ClassPrivate->GetName() != "ObjectProperty")
			return nullptr;

		return Object->GetPtr<UObject*>(*(int*)(__int64(Property) + Offsets::Offset_Internal));
	}

	inline std::string Describe(UObject** Pointer) { return !Pointer ? "not found" : *Pointer ? (*Pointer)->GetName() : "none"; }

	inline std::string Rotation(UObject* Object, const std::string& Name)
	{
		int Offset = Object ? Object->GetOffset(Name, false) : -1;

		if (Offset == -1)
			return "unknown";

		auto Value = Object->GetPtr<float>(Offset); // pitch, yaw, roll
		return std::format("{:.0f}/{:.0f}", Value[0], Value[1]);
	}

	// The floor that the turret's trap was placed on.
	inline UObject* FindFloor(AActor* Turret)
	{
		static auto TrapClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingTrap");
		UObject* Floor = nullptr;

		if (!TrapClass)
			return nullptr;

		auto At = Turret->GetActorLocation();
		auto Traps = UGameplayStatics::GetAllActorsOfClass(GetWorld(), TrapClass);
		double Closest = 300.0 * 300.0;

		for (int i = 0; i < Traps.Num(); ++i)
		{
			auto Trap = Traps.at(i);

			if (!Trap || Trap->GetName().find("MountedTurret") == std::string::npos)
				continue;

			auto Place = Trap->GetActorLocation();
			double X = Place.X - At.X, Y = Place.Y - At.Y, Z = Place.Z - At.Z, Distance = X * X + Y * Y + Z * Z;
			auto Attached = GetPointer(Trap, "AttachedTo");

			if (Distance < Closest)
			{
				Closest = Distance;
				Floor = Attached ? *Attached : nullptr;
				static int Logged = 0;

				if (Logged++ < 20)
					LOG_INFO(LogDev, "Turret: {} belongs to {}, attached to {}.", Turret->GetName(), Trap->GetName(), Describe(Attached));
			}
		}

		Traps.Free();
		return Floor;
	}

	// Called several times a second for each player's pawn.
	inline void Tick(AFortPlayerPawn* Pawn, UObject* Controller, bool bServer)
	{
		static auto TurretClass = FindObject<UClass>(L"/Script/FortniteGame.FortMountedTurret");
		static std::map<UObject*, UObject*> LastGun; // by pawn
		static ULONGLONG NextLog = 0;
		static int Logged = 0;
		auto Turret = TurretClass && Pawn ? (AActor*)Pawn->GetVehicle() : nullptr;

		if (!Turret || !Turret->IsA(TurretClass))
		{
			if (!LastGun.empty())
				LastGun.erase(Pawn);

			return;
		}

		auto Gun = (UObject*)Pawn->GetCurrentWeapon();
		auto Floor = GetPointer(Turret, "ActorBase");
		auto GunsTurret = GetPointer(Gun, "MountedTurretCached");
		auto& Last = LastGun[Pawn];

		if (Last != Gun) // just got in, or the gun only arrived now
		{
			Last = Gun;
			LOG_INFO(LogDev, "Turret: {} in {}, floor {}, gun {} with turret {}, instigator {}.", Pawn->GetName(), Turret->GetName(), Describe(Floor), Gun ? Gun->GetName() : "none",
				Describe(GunsTurret), Describe(GetPointer(Gun, "Instigator")));

			// The server sends the floor to the players by itself.
			if (bServer && Floor && !*Floor)
			{
				if (auto Found = FindFloor(Turret))
				{
					*Floor = Found;
					Turret->ForceNetUpdate();
					LOG_INFO(LogDev, "Turret: {} didn't know its floor, it's {}.", Turret->GetName(), Found->GetName());
				}
			}
		}

		if (GunsTurret && !*GunsTurret)
		{
			*GunsTurret = Turret;
			LOG_INFO(LogDev, "Turret: {} didn't know its turret, it's {}.", Gun->GetName(), Turret->GetName());
		}

		if (GetTickCount64() >= NextLog && Logged < 100)
		{
			++Logged;
			NextLog = GetTickCount64() + 1000;
			LOG_INFO(LogDev, "Turret: aim {}, wanted {}, the player looks {} (pitch/yaw), floor {}.", Rotation(Turret, "CurrentAimOrientation"), Rotation(Turret, "TargetAimOrientation"),
				Rotation(Controller, "ControlRotation"), Describe(Floor));
		}
	}
}
