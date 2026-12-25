#pragma once

// A bot that something keeps from walking on breaks it with its pickaxe, like a player would (FISH's idea). Not for doors
// (those are opened, fishbots_nav.h), chests, or things that can't be damaged.

#include "fishbots.h"
#include "fishbots_stuck.h"
#include "BuildingSMActor.h"
#include "BuildingContainer.h"
#include "net26.h"

namespace FishBots
{
	namespace Smash
	{
		constexpr float PushFor = 2.f;       // Seconds of walking against something before the pickaxe comes out.
		constexpr float StandFor = 6.f;      // The same when we can't tell whether it wants to move.
		constexpr float SwingTime = 0.9f;
		constexpr float NoEffectAfter = 1.5f; // Seconds of swinging without damage before the hit is applied directly.
		constexpr float GiveUpAfter = 5.f;   // ... before it's taken as unbreakable.
		constexpr float LongestTime = 20.f;
		constexpr float DamagePerSwing = 50.f;

		inline int Started = 0, Broken = 0, Direct = 0, GivenUp = 0;

		// Is it trying to walk right now?
		inline bool IsPushing(Bot* B)
		{
			static FnCall Acceleration("/Script/Engine.CharacterMovementComponent.GetCurrentAcceleration");
			static int MovementOffset = B->Pawn->GetOffset("CharacterMovement", false);
			auto Movement = MovementOffset == -1 ? nullptr : B->Pawn->Get<UObject*>(MovementOffset);

			if (!Movement || !Acceleration.IsValid())
				return false;

			Acceleration.Reset().Call(Movement);
			auto Now = Acceleration.Get<FVector>("ReturnValue", FVector());
			return std::abs((double)Now.X) + std::abs((double)Now.Y) > 1;
		}

		inline bool CanBreak(Bot* B, AActor* Actor)
		{
			if (!Actor || Actor->IsActorBeingDestroyed() || !Cast<ABuildingSMActor>(Actor) || Cast<ABuildingContainer>(Actor) || Net26::IsRealDoor(Actor)
				|| ((UObject*)Actor->ClassPrivate)->GetName().find("VendingMachine") != std::string::npos) // One broke a vending machine.
				return false;

			if (std::find(B->Unbreakable.begin(), B->Unbreakable.end(), Actor->InternalIndex) != B->Unbreakable.end() || ((ABuildingSMActor*)Actor)->IsDestroyed())
				return false;

			int Offset = Actor->GetOffset("bCanBeDamaged", false);
			return Offset == -1 || Actor->ReadBitfieldValue(Offset, GetFieldMask(Actor->GetProperty("bCanBeDamaged", false)));
		}

		// What's right in front of the bot, at the height of its chest or its knees.
		inline AActor* FindObstacle(Bot* B, float& OutYaw, float& OutPitch)
		{
			auto Location = B->Pawn->GetActorLocation();
			double Yaw = Stuck::BodyYaw(B->Pawn);

			for (double Side : { 0.0, 35.0, -35.0 })
			{
				for (double Height : { 20.0, -50.0 })
				{
					double Angle = (Yaw + Side) * 3.14159265358979 / 180.0;
					FVector From(Location.X, Location.Y, Location.Z + Height);
					FVector To(From.X + std::cos(Angle) * 160.0, From.Y + std::sin(Angle) * 160.0, From.Z);
					auto Hit = Stuck::Trace(B->Pawn, From, To);
					auto Owner = Hit.bHit && !Hit.bFloor && Hit.Component ? ((UActorComponent*)Hit.Component)->GetOwner() : nullptr;

					if (CanBreak(B, Owner))
					{
						OutYaw = (float)(Yaw + Side);
						OutPitch = Height < 0 ? -30.f : -5.f;
						return Owner;
					}
				}
			}

			return nullptr;
		}

		// Called at every decision of a bot on the ground, whoever drives it.
		inline void Watch(Bot* B, float Time)
		{
			if (Fortnite_Version < 26 || B->SmashActor)
				return;

			auto Location = B->Pawn->GetActorLocation();

			if (B->BlockedSince < 0.f || B->BlockedSince > Time || Dist2D(Location, B->BlockedAnchor) > 100 || B->State == EBotState::Fighting || B->bFiring
				|| Brain::IsHealing(B) || Native::GetMovementMode(B->Pawn) != 1)
			{
				B->BlockedAnchor = Location;
				B->BlockedSince = Time;
				B->PushingCount = 0;
				return;
			}

			bool bWantsToMove = IsPushing(B) || ((!B->bNative || B->bTreePaused) && (B->bHasMoveTarget || B->TargetContainer));
			B->PushingCount += bWantsToMove ? 1 : 0;
			float Still = Time - B->BlockedSince;

			// A decision comes four times a second: it pushed for at least half of the time.
			if (!(Still > PushFor && B->PushingCount * 0.25f > Still * 0.5f) && Still < StandFor)
				return;

			if (Time < B->NextSmashTime && B->NextSmashTime < Time + 10.f)
				return;

			B->NextSmashTime = Time + 1.f;

			auto Actor = FindObstacle(B, B->SmashYaw, B->SmashPitch);

			if (!Actor || !B->Inventory || !B->Inventory->GetPickaxeInstance())
				return;

			B->SmashActor = Actor;
			B->SmashIndex = Actor->InternalIndex;
			B->SmashSince = B->SmashHitTime = Time;
			B->SmashSwingTime = -1.f;
			B->SmashHealth = ((ABuildingSMActor*)Actor)->GetHealth();
			B->bSmashWorked = B->bSmashDirect = false;
			Net26::EnsureAuthority(Actor);
			Started++;
		}

		inline void End(Bot* B, float Time, const char* Why)
		{
			static int Logged = 0;

			if (Logged++ < 60)
				LOG_INFO(LogBots, "FishBots: {} stops breaking {} after {:.1f}s: {} (its swings {}).", Stuck::BotName(B),
					IsLive(B->SmashActor, B->SmashIndex) ? B->SmashActor->GetName() : "something", Time - B->SmashSince, Why,
					B->bSmashDirect ? "did nothing, damage applied directly" : B->bSmashWorked ? "worked" : "did nothing yet");

			StopFiring(B);
			B->SmashActor = nullptr;
			B->SmashIndex = -1;
			B->BlockedSince = B->StuckSince = -1.f;
			B->PathTime = -100.f; // The way may be free now.
			B->StuckCount = 0;
			EquipBestWeapon(B);
		}

		// Called every frame while our brain drives the bot. True while it's busy breaking something.
		inline bool Tick(Bot* B, float Time, bool bThink)
		{
			if (!B->SmashActor)
				return false;

			auto Building = (ABuildingSMActor*)B->SmashActor;

			if (!IsLive(B->SmashActor, B->SmashIndex) || Building->IsActorBeingDestroyed() || Building->IsDestroyed())
			{
				Broken++;
				End(B, Time, "it's gone");
				return false;
			}

			if (B->State == EBotState::Fighting || Time - B->LastHitTime < 1.f || (bThink && B->bHasWeapon && Brain::FindTarget(B, Time)))
			{
				End(B, Time, "a fight");
				return false;
			}

			if (Dist2D(B->Pawn->GetActorLocation(), B->BlockedAnchor) > 250 || Time - B->SmashSince > LongestTime)
			{
				End(B, Time, "out of reach or time");
				return false;
			}

			if (bThink)
			{
				auto Pickaxe = B->Inventory->GetPickaxeInstance();
				auto Def = Pickaxe ? (UFortWeaponItemDefinition*)Pickaxe->GetItemEntry()->GetItemDefinition() : nullptr;
				auto Held = B->Pawn->GetCurrentWeapon();

				if (Def && (!Held || Held->GetWeaponData() != Def))
				{
					StopFiring(B);
					EquipAndLog(B, Def, Pickaxe->GetItemEntry()->GetItemGuid());
				}

				float Health = Building->GetHealth();

				if (Health < B->SmashHealth - 0.5f)
				{
					B->SmashHitTime = Time;
					B->bSmashWorked = true;
				}

				B->SmashHealth = Health;

				if (Time - B->SmashHitTime > GiveUpAfter)
				{
					GivenUp++;
					B->Unbreakable.push_back(B->SmashIndex);
					End(B, Time, "it can't be broken");
					return false;
				}
			}

			Nav::TakeView(B);
			Brain::TurnTowards(B, B->SmashYaw, B->SmashPitch, Time);

			// Let go and swing again, or some weapons only fire once.
			if (B->SmashSwingTime < 0.f || Time - B->SmashSwingTime > SwingTime)
			{
				B->SmashSwingTime = Time;
				StopFiring(B);
				Brain::Fire(B, true);

				if (B->bSmashDirect || (!B->bSmashWorked && Time - B->SmashSince > NoEffectAfter))
				{
					static FnCall Apply("/Script/Engine.GameplayStatics.ApplyDamage");
					static auto Library = FindObject<UObject>("/Script/Engine.Default__GameplayStatics");

					if (!B->bSmashDirect)
						Direct++;

					B->bSmashDirect = true;

					if (Apply.IsValid() && Library)
						Apply.Reset().Set<UObject*>("DamagedActor", Building).Set("BaseDamage", DamagePerSwing).Set<UObject*>("EventInstigator", B->Controller)
							.Set<UObject*>("DamageCauser", B->Pawn).Call(Library);
				}
			}

			return true;
		}

		inline void LogSummary()
		{
			if (Started > 0)
				LOG_INFO(LogBots, "FishBots obstacles: {} started, {} broken, {} not breakable, {} needed direct damage.", Started, Broken, GivenUp, Direct);

			Started = Broken = Direct = GivenUp = 0;
		}
	}
}
