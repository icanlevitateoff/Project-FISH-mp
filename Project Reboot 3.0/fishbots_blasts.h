#pragma once

// 26.30: the damage message of a rocket or grenade names no victim, so OnPawnHit never learns who hit the bot (FISH's direct
// rocket hit counted for nobody). Remember where explosives go off and whose they are. When a bot loses health and no
// bullet explains it, the closest one gets the credit.

#include "fishbots.h"
#include "FortWeapon.h"
#include "ActorComponent.h"

namespace FishBots::Blasts
{
	constexpr float Reach = 800.f;      // From the blast to the middle of the bot. Rockets reach about 400.
	constexpr float Fresh = 1.f;        // Seconds a blast counts.
	constexpr float FlightTime = 4.f;   // Seconds a rocket may fly, for a shot we only know the direction of.
	constexpr float MaxAimOff = 12.f;   // Degrees.

	struct FBlast
	{
		const char* Source = "";
		AFortPawn* Pawn = nullptr;
		int PawnIndex = -1;
		AFortPlayerStateAthena* State = nullptr;
		int StateIndex = -1;
		UObject* Weapon = nullptr;
		int WeaponIndex = -1;
		FVector Where;
		bool bHasPlace = false;
		FVector From; // The shooter, and where it looked.
		float Yaw = 0.f;
		float Time = 0.f;
		AActor* Projectile = nullptr; // Still flying: Where follows it.
		int ProjectileIndex = -1;
	};

	inline std::vector<FBlast> Recent;

	// The pawn behind a weapon, projectile or controller.
	inline AFortPawn* FindShooter(AActor* Actor)
	{
		for (int Depth = 0; Actor && Depth < 4; ++Depth)
		{
			if (auto Pawn = Cast<AFortPawn>(Actor))
				return Pawn;

			static auto ControllerClass = FindObject<UClass>(L"/Script/Engine.Controller");

			if (ControllerClass && Actor->IsA(ControllerClass))
				return Cast<AFortPawn>(((AController*)Actor)->GetPawn());

			int InstigatorOffset = Actor->GetOffset("Instigator", false);

			if (auto Pawn = InstigatorOffset == -1 ? nullptr : Cast<AFortPawn>(Actor->Get<AActor*>(InstigatorOffset)))
				return Pawn;

			Actor = Actor->GetOwner();
		}

		return nullptr;
	}

	inline FBlast* Add(const char* Source, AFortPawn* Shooter, UObject* Weapon)
	{
		if (!Shooter)
			return nullptr;

		int StateOffset = Shooter->GetOffset("PlayerState", false);
		auto State = StateOffset == -1 ? nullptr : Cast<AFortPlayerStateAthena>(Shooter->Get<UObject*>(StateOffset));

		if (!State)
			return nullptr;

		if (Recent.size() >= 200)
			Recent.erase(Recent.begin());

		FBlast Blast;
		Blast.Source = Source;
		Blast.Pawn = Shooter;
		Blast.PawnIndex = Shooter->InternalIndex;
		Blast.State = State;
		Blast.StateIndex = State->InternalIndex;
		Blast.Weapon = Weapon;
		Blast.WeaponIndex = Weapon ? Weapon->InternalIndex : -1;
		Blast.From = Shooter->GetActorLocation();
		Blast.Time = Now();

		if (auto Controller = (AController*)Shooter->GetController())
			Blast.Yaw = (float)Brain::GetControlRotation(Controller).Yaw;

		Recent.push_back(Blast);
		return &Recent.back();
	}

	inline UObject* HeldWeapon(AFortPawn* Pawn)
	{
		auto Held = Pawn ? Pawn->GetCurrentWeapon() : nullptr;
		return Held ? Held->GetWeaponData() : nullptr;
	}

	inline bool IsExplosive(UObject* Weapon)
	{
		return Weapon && Brain::Classify((UFortItemDefinition*)Weapon).Role == Brain::EWeaponRole::Explosive;
	}

	// A damage message without a victim (FortPawn.cpp).
	inline void OnCue(AFortPawn* Shooter, const FVector& Where)
	{
		auto Weapon = HeldWeapon(Shooter);

		if (!IsExplosive(Weapon))
			return;

		auto Blast = Add("its shot", Shooter, Weapon);

		if (!Blast)
			return;

		Blast->Where = Where;
		Blast->bHasPlace = std::abs((double)Where.X) + std::abs((double)Where.Y) > 1;

		static int Logged = 0;

		if (Logged++ < 20)
			LOG_INFO(LogBots, "FishBots: explosive shot by {}, at {:.0f} {:.0f} {:.0f}, {:.0f} from the shooter.", Blast->State->GetPlayerName().ToString(),
				(double)Where.X, (double)Where.Y, (double)Where.Z, (double)Dist3D(Where, Blast->From));
	}

	// An explosive damaged a building (BuildingActor.cpp).
	inline void OnBuildingHit(AActor* Building, AActor* Causer)
	{
		auto Held = Building ? Cast<AFortWeapon>(Causer) : nullptr;
		UObject* Weapon = Held ? Held->GetWeaponData() : nullptr;

		if (!IsExplosive(Weapon))
			return;

		if (auto Blast = Add("a building it hit", FindShooter(Held), Weapon))
		{
			Blast->Where = Building->GetActorLocation();
			Blast->bHasPlace = true;
		}
	}

	// Something was thrown or fired (abilitytrace26.h).
	inline void OnProjectile(AActor* Projectile)
	{
		auto Shooter = FindShooter(Projectile);

		if (auto Blast = Add("its projectile", Shooter, HeldWeapon(Shooter)))
		{
			Blast->Projectile = Projectile;
			Blast->ProjectileIndex = Projectile->InternalIndex;
			Blast->Where = Projectile->GetActorLocation();
			Blast->bHasPlace = true;
		}
	}

	// A bullet that flies (snipers, DMRs) hit a pawn, before its damage (die.h). Its damage message names no victim either.
	inline void OnProjectileHit(AActor* Projectile, UFunction* Function, void* Parameters)
	{
		if (Shots28::OnWeaponHit(Projectile, Function, Parameters)) // A gun reports its own bullets.
			return;

		static int ComponentOffset = FindOffsetStruct("/Script/Engine.HitResult", "Component", false);
		static auto HitResult = (UStruct*)FindObject("/Script/Engine.HitResult");
		auto Shooter = FindShooter(Projectile);
		AFortPawn* Victim = nullptr;

		// The hit result is the first thing it's called with.
		if (HitResult && ComponentOffset > 0 && ((UStruct*)Function)->GetPropertiesSize() >= HitResult->GetPropertiesSize())
		{
			auto Component = ((TWeakObjectPtr<UObject>*)((uint8*)Parameters + ComponentOffset))->Get();
			static auto ComponentClass = FindObject<UClass>(L"/Script/Engine.ActorComponent");
			Victim = Component && ComponentClass && Component->IsA(ComponentClass) ? Cast<AFortPawn>(((UActorComponent*)Component)->GetOwner()) : nullptr;
		}

		static int Logged = 0;
		static int BoneOffset = FindOffsetStruct("/Script/Engine.HitResult", "BoneName", false);

		if (!Victim)
			return;

		// The same bullet reports its hit up to 23 times.
		static std::vector<std::pair<int, float>> Seen;
		float Time = Now();
		std::erase_if(Seen, [&](const std::pair<int, float>& Old) { return Old.second > Time || Time - Old.second > 1.f; });

		for (auto& [Index, Last] : Seen)
		{
			if (Index == Projectile->InternalIndex)
			{
				Last = Time;
				return;
			}
		}

		Seen.push_back({ Projectile->InternalIndex, Time });

		if (Logged++ < 60)
			LOG_INFO(LogBots, "FishBots: bullet {} of {} hit {} (part {}, bone {}).", Projectile->GetName(), Shooter ? Shooter->GetName() : "nobody", Victim->GetName(),
				((TWeakObjectPtr<UObject>*)((uint8*)Parameters + ComponentOffset))->Get()->GetName(),
				BoneOffset > 0 ? ((FName*)((uint8*)Parameters + BoneOffset))->ToString() : "unknown");

		OnPawnHit(Shooter, Victim, -1.f);
	}

	// Every frame, before the bots.
	inline void Tick(float Time)
	{
		for (auto& Blast : Recent)
		{
			if (!Blast.Projectile)
				continue;

			if (!IsLive(Blast.Projectile, Blast.ProjectileIndex) || Blast.Projectile->IsActorBeingDestroyed())
			{
				Blast.Projectile = nullptr;
				continue;
			}

			Blast.Where = Blast.Projectile->GetActorLocation();
			Blast.Time = Time;
		}

		std::erase_if(Recent, [&](const FBlast& Blast) { return Blast.Time > Time + 1.f || Time - Blast.Time > FlightTime; });
	}

	// Every frame for every bot with a pawn, before its death is noticed.
	inline void Watch(Bot* B, float Time)
	{
		float Health = Brain::HealthAndShield(B->Pawn);

		if (Health < B->BlastHealth - 0.5f)
			B->HurtTime = Time;

		B->BlastHealth = Health;

		if (B->HurtTime < 0.f || B->HurtTime > Time || Time - B->HurtTime > 0.3f)
			return;

		if (B->LastHitTime >= B->HurtTime - 0.5f) // A bullet, or credited already.
		{
			B->HurtTime = -1.f;
			return;
		}

		auto Location = B->Pawn->GetActorLocation();
		FBlast* Best = nullptr;
		double BestScore = 1e18;

		for (auto& Blast : Recent)
		{
			if (Blast.State == B->PlayerState || !IsLive(Blast.State, Blast.StateIndex) || !IsLive(Blast.Pawn, Blast.PawnIndex))
				continue;

			double Score = 1e18;

			if (Blast.bHasPlace && Time - Blast.Time <= Fresh && Dist3D(Blast.Where, Location) <= Reach)
			{
				Score = Dist3D(Blast.Where, Location);
			}
			else if (IsLive(Blast.Weapon, Blast.WeaponIndex) && IsExplosive(Blast.Weapon))
			{
				float Off = std::abs(Brain::NormalizeAngle((float)LookAt(Blast.From, Location).Yaw - Blast.Yaw));

				if (Off <= MaxAimOff && Dist3D(Blast.From, Location) < 25000)
					Score = 10000.0 + Off * 100.0; // Only when no blast was close.
			}

			if (Score < BestScore)
			{
				BestScore = Score;
				Best = &Blast;
			}
		}

		if (!Best)
			return;

		CreditHit(B, Best->Pawn, IsLive(Best->Weapon, Best->WeaponIndex) ? Best->Weapon : nullptr);
		B->HurtTime = -1.f;

		static int Logged = 0;

		if (Logged++ < 60)
			LOG_INFO(LogBots, "FishBots: {} was hit by an explosive of {} (known from {}, {:.0f} away, {:.2f}s ago).", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot",
				Best->State->GetPlayerName().ToString(), Best->Source, Best->bHasPlace ? (double)Dist3D(Best->Where, Location) : -1.0, Time - Best->Time);
	}
}
