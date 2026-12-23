#pragma once

// The kill feed: the game shows a line when a player state's DeathInfo arrives. For human players our death hook fills it
// in (ClientOnPawnDiedHook), but a bot has no player controller and never gets there, so we do it here.

#include "fishbots.h"

namespace FishBots
{
	inline uint8 DeathCause(const char* Name)
	{
		static auto Enum = FindObject<UEnum>("/Script/FortniteGame.EDeathCause");
		auto Value = Enum ? Enum->GetValue(Name) : -1;
		return Value >= 0 && Value < 256 ? (uint8)Value : 0;
	}

	// The icon and the wording depend on it.
	inline const char* DeathCauseName(Bot* B, AFortPawn* KillerPawn)
	{
		if (!KillerPawn)
			return IsInStorm(B->LastKnownLocation) ? "OutsideSafeZone" : "Unspecified";

		auto Weapon = KillerPawn->GetCurrentWeapon();

		switch (Weapon ? Brain::Classify(Weapon->GetWeaponData<UFortItemDefinition>()).Role : Brain::EWeaponRole::None)
		{
		case Brain::EWeaponRole::Shotgun: return "Shotgun";
		case Brain::EWeaponRole::Rifle: return "Rifle";
		case Brain::EWeaponRole::SMG: return "SMG";
		case Brain::EWeaponRole::Pistol: return "Pistol";
		case Brain::EWeaponRole::Sniper: return "Sniper";
		case Brain::EWeaponRole::Melee: return "Melee";
		default: return "Unspecified";
		}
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

		auto Info = (uint8*)State->GetDeathInfo();
		auto CauseName = DeathCauseName(B, KillerPawn);
		auto Location = B->Pawn ? B->Pawn->GetActorLocation() : B->LastKnownLocation;
		AActor* Finisher = KillerState ? KillerState : State; // Yourself means nobody: storm, fall.

		State->ClearDeathInfo();
		WriteFinisherOrDowner(Info, Finisher);
		Info[MemberOffsets::DeathInfo::DeathCause] = FishBots::DeathCause(CauseName);

		if (MemberOffsets::DeathInfo::DeathLocation != -1)
			*(FVector*)(Info + MemberOffsets::DeathInfo::DeathLocation) = Location;

		if (MemberOffsets::DeathInfo::Distance != -1)
			*(float*)(Info + MemberOffsets::DeathInfo::Distance) = KillerPawn ? (float)Dist3D(KillerPawn->GetActorLocation(), Location) : 0.f;

		if (MemberOffsets::DeathInfo::bInitialized != -1)
			*(bool*)(Info + MemberOffsets::DeathInfo::bInitialized) = true;

		State->OnRep_DeathInfo();
		State->ForceNetUpdate();

		if (Logged++ < 60)
			LOG_INFO(LogBots, "FishBots: kill feed: {} by {}, cause {} ({}).", State->GetPlayerName().ToString(), KillerState ? KillerState->GetPlayerName().ToString() : "nobody",
				CauseName, (int)Info[MemberOffsets::DeathInfo::DeathCause]);
	}
}
