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

	inline AActor* GetTurret(AFortPlayerPawn* Pawn)
	{
		static auto TurretClass = FindObject<UClass>(L"/Script/FortniteGame.FortMountedTurret");
		auto Vehicle = TurretClass && Pawn ? (AActor*)Pawn->GetVehicle() : nullptr;
		return Vehicle && Vehicle->IsA(TurretClass) ? Vehicle : nullptr;
	}

	// The turret's gun as an item, so not in the turret's seat.
	inline bool IsCarriedGun(AFortPlayerPawn* Pawn, UFortWorldItemDefinition* Definition)
	{
		return Fortnite_Version < 11 && Pawn && Definition && Definition->GetName() == "MountedTurret_Weapon" && !GetTurret(Pawn);
	}

	// The turret's gun can be given as an item too. The game doesn't let go of it, as it's meant for the seat, so it would fill its
	// slot for good. Outside of a turret it may be dropped and swapped like other guns.
	inline bool CanBeDropped(AFortPlayerPawn* Pawn, UFortWorldItemDefinition* Definition)
	{
		if (!Definition)
			return false;

		return Definition->CanBeDropped() || IsCarriedGun(Pawn, Definition);
	}

	// The player's game asks its own copy of the settings. The server doesn't change them, because all players share them there.
	inline void AllowDropOnClient(bool bAllow)
	{
		auto Definition = FindObject<UFortWorldItemDefinition>(L"/Game/Athena/Items/Traps/MountedTurret/MountedTurret_Weapon.MountedTurret_Weapon");

		if (!Definition)
			return;

		static int Logged = 0;

		for (std::string Name : { "bCanBeDropped", "bCanBeReplacedByPickup" })
		{
			auto Offset = Definition->GetOffset(Name, false);

			if (Offset == -1)
				continue;

			auto FieldMask = GetFieldMask(Definition->GetProperty(Name, false));
			bool bNow = Definition->ReadBitfieldValue(Offset, FieldMask);
			static std::map<std::string, bool> Own; // what the game set
			bool bOwn = Own.emplace(Name, bNow).first->second;

			if (bNow == (bAllow || bOwn))
				continue;

			Definition->SetBitfieldValue(Offset, FieldMask, bAllow || bOwn);

			if (Logged++ < 20)
				LOG_INFO(LogDev, "Turret: the gun's {} is {} now.", Name, bAllow || bOwn ? "on" : "off");
		}
	}

	// Called several times a second for each player's pawn.
	inline void Tick(AFortPlayerPawn* Pawn, UObject* Controller, bool bServer)
	{
		static std::map<UObject*, UObject*> LastGun; // by pawn
		static ULONGLONG NextLog = 0;
		static int Logged = 0;
		auto Turret = GetTurret(Pawn);

		if (!bServer && Pawn)
			AllowDropOnClient(!Turret);

		if (!Turret)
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
