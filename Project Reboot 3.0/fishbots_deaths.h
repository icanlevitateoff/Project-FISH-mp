#pragma once

// The kill feed: the game shows a line when a player state's DeathInfo arrives. For human players our death hook fills it
// in (ClientOnPawnDiedHook), but a bot has no player controller and never gets there, so we do it here.

#include "fishbots.h"
#include "GameplayTagContainer.h"
#include "scope26.h"

uint8 ToDeathCause(const FGameplayTagContainer& TagContainer, bool bWasDBNO, AFortPawn* Pawn); // FortPlayerController.cpp

namespace FishBots
{
	inline uint8 DeathCause(const char* Name)
	{
		static auto Enum = FindObject<UEnum>("/Script/FortniteGame.EDeathCause");
		auto Value = Enum ? Enum->GetValue(Name) : -1;
		return Value >= 0 && Value < 256 ? (uint8)Value : 0;
	}

	// What killed it: the gun of the last hit, else the storm or a fall. The game shows it in words in the feed.
	inline const char* DeathCauseName(Bot* B, UFortItemDefinition* Weapon, bool bByPlayer)
	{
		if (!bByPlayer)
		{
			if (IsInStorm(B->LastKnownLocation))
				return "OutsideSafeZone";

			bool bFell = Now() - B->LastFallTime < 2.f || (B->FallingSince >= 0.f && Now() - B->FallingSince > 0.7f);
			return bFell ? "FallDamage" : "Unspecified";
		}

		switch (Brain::Classify(Weapon).Role)
		{
		case Brain::EWeaponRole::Shotgun: return "Shotgun";
		case Brain::EWeaponRole::Rifle: return "Rifle";
		case Brain::EWeaponRole::SMG: return "SMG";
		case Brain::EWeaponRole::Pistol: return "Pistol";
		case Brain::EWeaponRole::Sniper: return "Sniper";
		case Brain::EWeaponRole::Melee: return "Melee";
		case Brain::EWeaponRole::Explosive: return "RocketLauncher";
		default: return "Unspecified";
		}
	}

	// The weapon's own tags ("Weapon.Ranged.Shotgun..."), which the game works the cause out from, or null.
	inline TArray<uint8>* GetWeaponTags(UObject* Weapon)
	{
		int Offset = Weapon ? Weapon->GetOffset("GameplayTags", false) : -1;
		auto Tags = Offset == -1 ? nullptr : Weapon->GetPtr<TArray<uint8>>(Offset); // A tag container starts with its tags, then their parents.
		return Tags && Tags->Num() > 0 && Tags->Num() < 64 ? Tags : nullptr;
	}

	inline void ReportDeath(Bot* B, AFortPlayerStateAthena* KillerState, AFortPawn* KillerPawn)
	{
		static int Logged = 0;
		auto State = B->PlayerState;

		if (!State || State->IsActorBeingDestroyed() || MemberOffsets::FortPlayerStateAthena::DeathInfo <= 0 || MemberOffsets::DeathInfo::FinisherOrDowner == -1)
		{
			if (Logged++ < 10)
				LOG_WARN(LogBots, "FishBots: no kill feed line for a bot (player state {}).", !State ? "gone" : State->IsActorBeingDestroyed() ? "being destroyed" : "without DeathInfo");

			return;
		}

		bool bByPlayer = KillerState && KillerState != State;
		UObject* Weapon = nullptr;

		if (bByPlayer && Brain::WasHitLately(B, Now()) && IsLive(B->LastHitWeapon, B->LastHitWeaponIndex))
			Weapon = B->LastHitWeapon;
		else if (auto Held = bByPlayer && KillerPawn ? KillerPawn->GetCurrentWeapon() : nullptr)
			Weapon = Held->GetWeaponData();

		auto Info = (uint8*)State->GetDeathInfo();
		auto CauseName = DeathCauseName(B, (UFortItemDefinition*)Weapon, bByPlayer);
		uint8 Cause = FishBots::DeathCause(CauseName);
		auto Location = HasLivePawn(B) ? B->Pawn->GetActorLocation() : B->LastKnownLocation;
		AActor* Finisher = bByPlayer ? KillerState : State; // Yourself means nobody: storm, fall.

		State->ClearDeathInfo();
		WriteFinisherOrDowner(Info, Finisher);

		// The gun's tags, and the cause the game itself gives them.
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		static auto TagsStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTagContainer");
		auto Tags = GetWeaponTags(Weapon);
		int GameCause = -1, TagCount = 0;

		if (Tags && TagStruct && TagsStruct && TagsStruct->GetPropertiesSize() == 2 * sizeof(TArray<uint8>))
		{
			TagCount = Tags->Num();
			GameCause = Scope26::FixCause(ToDeathCause(*(FGameplayTagContainer*)Tags, false, nullptr), KillerPawn, KillerState, KillerPawn ? Dist3D(KillerPawn->GetActorLocation(), Location) : 0.0);

			if (GameCause > 0 && GameCause != FishBots::DeathCause("Unspecified"))
				Cause = (uint8)GameCause;

			if (MemberOffsets::DeathInfo::DeathTags > 0)
			{
				auto To = (TArray<uint8>*)(Info + MemberOffsets::DeathInfo::DeathTags);

				for (int i = 0; i < 2; ++i)
				{
					if (Tags[i].Num() > 0 && Tags[i].Num() < 256)
						To[i].CopyFromArray(Tags[i], TagStruct->GetPropertiesSize());
				}
			}
		}

		Info[MemberOffsets::DeathInfo::DeathCause] = Cause;

		if (MemberOffsets::DeathInfo::DeathLocation != -1)
			*(FVector*)(Info + MemberOffsets::DeathInfo::DeathLocation) = Location;

		if (MemberOffsets::DeathInfo::Distance != -1)
			*(float*)(Info + MemberOffsets::DeathInfo::Distance) = bByPlayer && KillerPawn ? (float)Dist3D(KillerPawn->GetActorLocation(), Location) : 0.f;

		if (MemberOffsets::DeathInfo::bInitialized != -1)
			*(bool*)(Info + MemberOffsets::DeathInfo::bInitialized) = true;

		State->OnRep_DeathInfo();
		State->ForceNetUpdate();

		if (Logged++ < 100)
			LOG_INFO(LogBots, "FishBots: kill feed: {} by {}, cause {} ({}), weapon {}, {} tags, the game says {}.", State->GetPlayerName().ToString(),
				bByPlayer ? KillerState->GetPlayerName().ToString() : "nobody", CauseName, (int)Cause, Weapon ? Weapon->GetName() : "none", TagCount, GameCause);
	}
}
