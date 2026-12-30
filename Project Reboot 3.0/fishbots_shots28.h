#pragma once

// 28.00: what a bullet does on the server.
//
// The rifles, SMGs and pistols of Chapter 5 fire "lightweight projectiles": the game of the player who shot flies the
// bullet, and tells the server what it hit (FortWeaponRanged.ServerNotifyPawnHit). The server's half of that is empty in
// a client build, so no bullet of these guns did any damage: not a player's, and bots have no game that could tell.
//
//   - OnWeaponHit: does the damage when a player's game reports a hit.
//   - OnBotShot: works out where a bot's bullet goes, from its view, for every round its gun used.
//
// The damage itself goes through the game's own TakeDamage, which is complete. The numbers come from the weapon's stats:
// by distance, and more for the head. Shotguns hit by themselves and are left alone.

#include "fishbots.h"

namespace FishBots
{
	namespace Shots28
	{
		constexpr double Range = 15000.0;
		constexpr double BodyRadius = 38.0, BodyBelow = 92.0, BodyAbove = 88.0; // Of a standing pawn, from its middle.

		inline bool IsOn() { return Fortnite_Version >= 28 && Fortnite_Version < 29; }

		struct FShotHit
		{
			AFortPawn* Shooter = nullptr;
			int ShooterIndex = -1;
			AFortWeapon* Weapon = nullptr;
			int WeaponIndex = -1;
			AActor* Actor = nullptr;
			int ActorIndex = -1;
			double Distance = 0;
			bool bHead = false;
		};

		inline std::vector<FShotHit> Waiting; // Bots' hits: their damage is done outside the loop over all bots, since it can kill one.

		// Hits that are already counted, so the game's damage message about them isn't counted again.
		struct FCounted { int Shooter, Victim; float Time; };
		inline std::vector<FCounted> Counted;

		inline bool WasCounted(AFortPawn* Shooter, AFortPawn* Victim)
		{
			if (!IsOn() || !Shooter || !Victim)
				return false;

			float Time = Now();
			std::erase_if(Counted, [&](const FCounted& Old) { return Old.Time > Time || Time - Old.Time > 1.f; });

			for (auto It = Counted.begin(); It != Counted.end(); ++It)
			{
				if (It->Shooter == Shooter->InternalIndex && It->Victim == Victim->InternalIndex)
				{
					Counted.erase(It);
					return true;
				}
			}

			return false;
		}

		inline bool FiresLightBullets(AFortWeapon* Weapon)
		{
			static std::map<int, bool> Known; // By the object index of the weapon's class.
			auto Data = Weapon ? (UObject*)Weapon->GetWeaponData() : nullptr;

			if (!Data || !Weapon->ClassPrivate)
				return false;

			if (auto It = Known.find(Weapon->ClassPrivate->InternalIndex); It != Known.end())
				return It->second;

			bool bLight = false, bAsked = false;

			for (auto Object : { Data, (UObject*)Weapon })
			{
				auto Fn = Object->FindFunction("HasLightweightProjectile");

				if (!Fn)
					continue;

				std::vector<uint8> Params(((UStruct*)Fn)->GetPropertiesSize() + 16, 0);
				Object->ProcessEvent(Fn, Params.data());
				bLight = Params[0] != 0;
				bAsked = true;
				break;
			}

			Known[Weapon->ClassPrivate->InternalIndex] = bLight;
			LOG_INFO(LogBots, "Shots28: {} fires {}.", Weapon->ClassPrivate->GetName(), !bAsked ? "something unknown, left alone" : bLight ? "light bullets" : "ordinary shots");
			return bLight;
		}

		inline float Stat(uint8* Row, const char* Name)
		{
			static std::map<std::string, int> Offsets;
			auto It = Offsets.find(Name);

			if (It == Offsets.end())
			{
				int Offset = FindOffsetStruct("/Script/FortniteGame.FortRangedWeaponStats", Name, false);

				if (Offset <= 0)
					Offset = FindOffsetStruct("/Script/FortniteGame.FortBaseWeaponStats", Name, false);

				It = Offsets.emplace(Name, Offset).first;
			}

			return Row && It->second > 0 ? *(float*)(Row + It->second) : 0.f;
		}

		// Between the four distances of the stats table. Prefix is "Dmg" or "EnvDmg" (buildings).
		inline float DamageAt(uint8* Row, const std::string& Prefix, double Distance)
		{
			static const char* Steps[] = { "PB", "Mid", "Long", "MaxRange" };
			static const char* Ranges[] = { "RngPB", "RngMid", "RngLong", "RngMax" };
			float Damage = Stat(Row, (Prefix + "PB").c_str());
			float From = Stat(Row, "RngPB");

			if (Distance <= From)
				return Damage;

			for (int i = 1; i < 4; ++i)
			{
				float To = Stat(Row, Ranges[i]), Next = Stat(Row, (Prefix + Steps[i]).c_str());

				if (To <= From) // Not filled in for this gun.
					break;

				if (Distance <= To)
					return Damage + (Next - Damage) * (float)((Distance - From) / (To - From));

				Damage = Next;
				From = To;
			}

			return Damage;
		}

		inline AFortPlayerStateAthena* StateOf(AFortPawn* Pawn)
		{
			int Offset = Pawn->GetOffset("PlayerState", false);
			return Offset == -1 ? nullptr : Cast<AFortPlayerStateAthena>(Pawn->Get<UObject*>(Offset));
		}

		inline void DoDamage(const FShotHit& Hit)
		{
			static FnCall Apply("/Script/Engine.GameplayStatics.ApplyDamage");
			static auto Library = FindObject<UObject>("/Script/Engine.Default__GameplayStatics");
			auto Data = (UFortWeaponItemDefinition*)Hit.Weapon->GetWeaponData();
			auto Row = Data ? (uint8*)Data->GetStatsRow() : nullptr;
			auto Controller = Hit.Shooter->GetController();
			auto Victim = Cast<AFortPawn>(Hit.Actor);

			if (!Apply.IsValid() || !Library || !Row || !Controller || Hit.Actor->IsActorBeingDestroyed())
				return;

			float Damage = DamageAt(Row, Victim ? "Dmg" : "EnvDmg", Hit.Distance);

			if (Victim)
			{
				auto Mine = StateOf(Hit.Shooter), Theirs = StateOf(Victim);

				if (Victim == Hit.Shooter || Victim->GetHealth() <= 0 || (Mine && Theirs && Mine->GetTeamIndex() == Theirs->GetTeamIndex()))
					return;

				if (float Critical = Stat(Row, "DamageZone_Critical"); Hit.bHead && Critical > 1.f)
					Damage *= Critical;
			}

			if (Damage <= 0.f)
				return;

			float Before = Victim ? Victim->GetHealth() + Victim->GetShield() : 0.f;

			if (Victim) // Before the damage: it can be the last hit, and then the kill has to be this shooter's.
			{
				OnPawnHit(Hit.Shooter, Victim, Damage, Hit.bHead);

				if (Counted.size() < 200)
					Counted.push_back({ Hit.Shooter->InternalIndex, Victim->InternalIndex, Now() });
			}

			Apply.Reset().Set<UObject*>("DamagedActor", Hit.Actor).Set("BaseDamage", Damage).Set<UObject*>("EventInstigator", Controller)
				.Set<UObject*>("DamageCauser", Hit.Weapon).Call(Library);

			static int Logged = 0;

			if (Victim && Logged++ < 60)
				LOG_INFO(LogBots, "Shots28: {} hit {} with {} at {:.0f} for {:.1f}{}; health and shield {:.0f} -> {:.0f}.", Hit.Shooter->GetName(), Victim->GetName(),
					Hit.Weapon->GetName(), Hit.Distance, Damage, Hit.bHead ? " (head)" : "", Before, Victim->GetHealth() + Victim->GetShield());
		}

		// A player's game says what their bullet hit. True when Object is a gun, so nobody else has to look at it.
		inline bool OnWeaponHit(UObject* Object, UFunction* Function, void* Parameters)
		{
			auto Weapon = IsOn() ? Cast<AFortWeapon>(Object) : nullptr;

			if (!Weapon)
				return false;

			static int ComponentOffset = FindOffsetStruct("/Script/Engine.HitResult", "Component", false);
			static int BoneOffset = FindOffsetStruct("/Script/Engine.HitResult", "BoneName", false);
			static int PointOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactPoint", false);
			static auto HitResult = (UStruct*)FindObject("/Script/Engine.HitResult");
			static auto ComponentClass = FindObject<UClass>(L"/Script/Engine.ActorComponent");
			static int Logged = 0;

			if (!HitResult || !ComponentClass || ComponentOffset <= 0 || PointOffset <= 0 || !FiresLightBullets(Weapon)
				|| ((UStruct*)Function)->GetPropertiesSize() < HitResult->GetPropertiesSize())
				return true;

			auto Shooter = Blasts::FindShooter(Weapon);

			// A bot's gun never gets here from a player's game.
			if (!Shooter || std::any_of(AllBots.begin(), AllBots.end(), [&](Bot* B) { return B->Pawn == Shooter; }))
				return true;

			auto Raw = (uint8*)Parameters; // The hit result is its first parameter.
			auto Component = ((TWeakObjectPtr<UObject>*)(Raw + ComponentOffset))->Get();
			auto Actor = Component && Component->IsA(ComponentClass) ? ((UActorComponent*)Component)->GetOwner() : nullptr;
			auto Bone = BoneOffset > 0 ? ((FName*)(Raw + BoneOffset))->ToString() : std::string();

			if (Logged++ < 40)
				LOG_INFO(LogBots, "Shots28: {}'s game reports a hit on {} (bone {}).", Shooter->GetName(), Actor ? Actor->GetName() : "nothing the server knows", Bone);

			if (!Actor || !(Cast<AFortPawn>(Actor) || Cast<ABuildingActor>(Actor)))
				return true;

			FShotHit Hit;
			Hit.Shooter = Shooter;
			Hit.Weapon = Weapon;
			Hit.Actor = Actor;
			Hit.Distance = Dist3D(Shooter->GetActorLocation(), *(FVector*)(Raw + PointOffset));
			Hit.bHead = Bone == "head" || Bone == "Head";
			DoDamage(Hit);
			return true;
		}

		// How far along the line Direction (length 1) from Eye goes through this body, or -1.
		inline double ThroughBody(AFortPawn* Pawn, const FVector& Eye, const FVector& Direction, double& Height)
		{
			auto Where = Pawn->GetActorLocation();
			double X = Where.X - Eye.X, Y = Where.Y - Eye.Y;
			double Flat = Direction.X * Direction.X + Direction.Y * Direction.Y;

			if (Flat < 0.01) // Straight up or down.
				return -1;

			double Along = (X * Direction.X + Y * Direction.Y) / Flat;
			double OffX = X - Direction.X * Along, OffY = Y - Direction.Y * Along;

			if (Along <= 0 || Along > Range || OffX * OffX + OffY * OffY > BodyRadius * BodyRadius)
				return -1;

			Height = Eye.Z + Direction.Z * Along - Where.Z;
			return Height >= -BodyBelow && Height <= BodyAbove ? Along : -1;
		}

		// Called for the rounds a bot's gun just used.
		inline void OnBotShot(Bot* B, AFortWeapon* Weapon, int Rounds)
		{
			if (!IsOn() || !Weapon || !B->Pawn || Brain::CurrentRole(B) == Brain::EWeaponRole::Shotgun || !FiresLightBullets(Weapon))
				return;

			auto Eye = B->Pawn->GetActorLocation();
			Eye.Z += 60; // Where AimAt aims from.

			for (int i = 0; i < Rounds; ++i)
			{
				constexpr double ToRadians = 3.14159265358979 / 180.0;
				double Yaw = (B->Mind.AimYaw + RandomRange(-0.25f, 0.25f)) * ToRadians, Pitch = (B->Mind.AimPitch + RandomRange(-0.25f, 0.25f)) * ToRadians;
				FVector Direction(std::cos(Pitch) * std::cos(Yaw), std::cos(Pitch) * std::sin(Yaw), std::sin(Pitch));
				AFortPawn* Victim = nullptr;
				double Nearest = Range, HitHeight = 0;

				auto Try = [&](AFortPawn* Pawn)
				{
					double Height = 0;
					double Along = Pawn && Pawn != B->Pawn && Pawn->GetHealth() > 0 ? ThroughBody(Pawn, Eye, Direction, Height) : -1;

					if (Along > 0 && Along < Nearest)
					{
						Nearest = Along;
						HitHeight = Height;
						Victim = Pawn;
					}
				};

				Try(B->Target);

				for (auto Other : AllBots)
				{
					if (Other != B && Other->Pawn != B->Target && Other->IsAlive() && HasLivePawn(Other))
						Try(Other->Pawn);
				}

				FVector End(Eye.X + Direction.X * Nearest, Eye.Y + Direction.Y * Nearest, Eye.Z + Direction.Z * Nearest);
				auto InTheWay = Stuck::Trace(B->Pawn, Eye, End);
				AActor* Actor = Victim;
				double Distance = Nearest;

				if (InTheWay.bHit)
				{
					auto Owner = InTheWay.Component ? ((UActorComponent*)InTheWay.Component)->GetOwner() : nullptr;
					double Wall = Dist3D(Eye, InTheWay.Where);

					if (Owner != Victim && Wall < Nearest - BodyRadius)
					{
						Actor = Cast<ABuildingActor>(Owner);
						Distance = Wall;
					}
				}

				if (!Actor || Waiting.size() >= 500)
					continue;

				FShotHit Hit;
				Hit.Shooter = B->Pawn;
				Hit.ShooterIndex = B->Pawn->InternalIndex;
				Hit.Weapon = Weapon;
				Hit.WeaponIndex = Weapon->InternalIndex;
				Hit.Actor = Actor;
				Hit.ActorIndex = Actor->InternalIndex;
				Hit.Distance = Distance;
				Hit.bHead = Actor == Victim && HitHeight >= Brain::HeadOffset(Victim).Z - 14.0;
				Waiting.push_back(Hit);
			}
		}

		// Once per tick, before the bots think.
		inline void Tick()
		{
			if (Waiting.empty())
				return;

			auto Hits = std::move(Waiting);
			Waiting.clear();

			for (auto& Hit : Hits)
			{
				if (IsLive(Hit.Shooter, Hit.ShooterIndex) && IsLive(Hit.Weapon, Hit.WeaponIndex) && IsLive(Hit.Actor, Hit.ActorIndex) && Hit.Shooter->GetHealth() > 0)
					DoDamage(Hit);
			}
		}
	}
}
