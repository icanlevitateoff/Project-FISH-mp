#include "FortPawn.h"

#include "reboot.h"
#include "BuildingActor.h"
#include "net26.h"
#include "GameplayStatics.h"
#include "FortPlayerControllerAthena.h"
#include "fishbots.h"
#include "carcrash26.h"
#include "gamebots11.h"
#include "botmatch.h"

AFortWeapon* AFortPawn::EquipWeaponDefinition(UFortWeaponItemDefinition* WeaponData, const FGuid& ItemEntryGuid)
{
	static auto EquipWeaponDefinitionFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.EquipWeaponDefinition");

	FGuid TrackerGuid{};

	if (Fortnite_Version < 15.50)
	{
		struct { UObject* Def; FGuid Guid; AFortWeapon* Wep; } params{ WeaponData, ItemEntryGuid };
		this->ProcessEvent(EquipWeaponDefinitionFn, &params);
		return params.Wep;
	}
	else if (Fortnite_Version >= 15.50 && Fortnite_Version < 17)
	{
		struct { UObject* Def; FGuid Guid; FGuid TrackerGuid; AFortWeapon* Wep; } S16_params{ WeaponData, ItemEntryGuid, TrackerGuid };
		this->ProcessEvent(EquipWeaponDefinitionFn, &S16_params);
		return S16_params.Wep;
	}
	else
	{
		struct { UObject* Def; FGuid Guid; FGuid TrackerGuid; bool bDisableEquipAnimation; AFortWeapon* Wep; } S17_params{ WeaponData, ItemEntryGuid, TrackerGuid, false };
		this->ProcessEvent(EquipWeaponDefinitionFn, &S17_params);
		return S17_params.Wep;
	}

	return nullptr;
}

bool AFortPawn::PickUpActor(AActor* PickupTarget, UFortDecoItemDefinition* PlacementDecoItemDefinition)
{
	static auto fn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.PickUpActor");
	struct { AActor* PickupTarget; UFortDecoItemDefinition* PlacementDecoItemDefinition; bool ReturnValue; } AFortPawn_PickUpActor_Params{ PickupTarget, PlacementDecoItemDefinition };
	this->ProcessEvent(fn, &AFortPawn_PickUpActor_Params);

	return AFortPawn_PickUpActor_Params.ReturnValue;
}

void AFortPawn::OnRep_IsDBNO()
{
	static auto OnRep_IsDBNOFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.OnRep_IsDBNO");
	this->ProcessEvent(OnRep_IsDBNOFn);
}

float AFortPawn::GetShield()
{
	float Shield = 0;
	static auto GetShieldFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.GetShield");

	if (GetShieldFn)
		this->ProcessEvent(GetShieldFn, &Shield);
	
	return Shield;
}

float AFortPawn::GetHealth()
{
	float Health = 0;
	static auto GetHealthFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.GetHealth");

	if (GetHealthFn)
		this->ProcessEvent(GetHealthFn, &Health);

	return Health;
}

void AFortPawn::SetHealth(float NewHealth)
{
	static auto SetHealthFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.SetHealth");

	if (SetHealthFn)
		this->ProcessEvent(SetHealthFn, &NewHealth);
}

void AFortPawn::SetMaxHealth(float NewHealthVal)
{
	static auto SetMaxHealthFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.SetMaxHealth");

	if (!SetMaxHealthFn)
		return;

	this->ProcessEvent(SetMaxHealthFn, &NewHealthVal);
}

void AFortPawn::SetShield(float NewShield)
{
	static auto SetShieldFn = FindObject<UFunction>("/Script/FortniteGame.FortPawn.SetShield");

	if (SetShieldFn)
		this->ProcessEvent(SetShieldFn, &NewShield);
}

void AFortPawn::SetMaxShield(float NewShieldVal)
{
	static auto SetMaxShieldFn = FindObject<UFunction>("/Script/FortniteGame.FortPawn.SetMaxShield");

	if (SetMaxShieldFn)
		this->ProcessEvent(SetMaxShieldFn, &NewShieldVal);
}

void AFortPawn::NetMulticast_Athena_BatchedDamageCuesHook(UObject* Context, FFrame* Stack, void* Ret)
{
	auto Pawn = (AFortPawn*)Context;

	// 26.x damage check: one line per damage cue the server sends, with the victim's health, so a doubled hit
	// (two cues per shot, or one cue with twice the damage) shows in the log.
	if (HasServerFixes() || UsesGameBots())
	{
		static int Logged = 0;
		// Find the params by name: the non-shared struct holds the hit actor and the damage shown on screen.
		static std::string Layout;
		static int NonSharedOffset = -1, MagnitudeOffset = -1, HitActorOffset = -1, ShieldOffset = -1, FatalOffset = -1;
		static int CriticalOffset = -1, SharedMagnitudeOffset = -1, SharedCriticalOffset = -1;

		if (Layout.empty())
		{
			Layout = "?";

			for (auto FnPath : { "/Script/FortniteGame.FortPawn.NetMulticast_Athena_BatchedDamageCues", "/Script/FortniteGame.FortPlayerPawnAthena.NetMulticast_Athena_BatchedDamageCues" })
			{
				for (auto Name : { "NonSharedData", "BatchedDamageCuesNonShared", "NonShared" })
				{
					int Offset = FindOffsetStruct(FnPath, Name, false);

					if (Offset >= 0 && NonSharedOffset < 0)
					{
						NonSharedOffset = Offset;
						Layout = std::string(FnPath) + "." + Name;
					}
				}
			}

			auto Struct = "/Script/FortniteGame.AthenaBatchedDamageGameplayCues_NonShared";
			auto SharedStruct = "/Script/FortniteGame.AthenaBatchedDamageGameplayCues_Shared"; // the first parameter
			SharedMagnitudeOffset = FindOffsetStruct(SharedStruct, "Magnitude", false);
			SharedCriticalOffset = FindOffsetStruct(SharedStruct, "bIsCritical", false);
			MagnitudeOffset = FindOffsetStruct(Struct, "Magnitude", false);
			HitActorOffset = FindOffsetStruct(Struct, "HitActor", false);
			ShieldOffset = FindOffsetStruct(Struct, "bIsShield", false);
			FatalOffset = FindOffsetStruct(Struct, "bIsFatal", false);
			CriticalOffset = FindOffsetStruct(Struct, "bIsCritical", false);
			LOG_INFO(LogDev, "DamageCue: headshot flag at 0x{:x}; shared magnitude 0x{:x}, shared headshot flag 0x{:x}", CriticalOffset, SharedMagnitudeOffset, SharedCriticalOffset);
			LOG_INFO(LogDev, "DamageCue layout: {} at 0x{:x}, Magnitude 0x{:x}, HitActor 0x{:x}, bIsShield 0x{:x}, bIsFatal 0x{:x}", Layout,
				NonSharedOffset, MagnitudeOffset, HitActorOffset, ShieldOffset, FatalOffset);

			if (UsesGameBots())
			{
				for (auto Fn : { L"/Script/FortniteGame.FortPawn.NetMulticast_Athena_BatchedDamageCues", L"/Script/FortniteGame.FortPlayerPawnAthena.NetMulticast_Athena_BatchedDamageCues" })
					OldBuilds::DumpFields((UClass*)FindObject<UFunction>(Fn), { "" });

				for (auto Name : { L"/Script/FortniteGame.AthenaBatchedDamageGameplayCues_Shared", L"/Script/FortniteGame.AthenaBatchedDamageGameplayCues_NonShared", L"/Script/FortniteGame.AthenaBatchedDamageGameplayCues" })
					OldBuilds::DumpFields((UClass*)FindObject<UStruct>(Name), { "" });
			}
		}

		float Magnitude = -1.f;
		UObject* HitActor = nullptr;

		if (Stack && Stack->Locals && NonSharedOffset >= 0)
		{
			auto NonShared = Stack->Locals + NonSharedOffset;

			if (MagnitudeOffset >= 0)
				Magnitude = *(float*)(NonShared + MagnitudeOffset);

			if (HitActorOffset >= 0)
				HitActor = *(UObject**)(NonShared + HitActorOffset);
		}

		if (Magnitude < 0.f && Stack && Stack->Locals && SharedMagnitudeOffset > 0)
			Magnitude = *(float*)(Stack->Locals + SharedMagnitudeOffset);

		auto Victim = Cast<AFortPawn>(HitActor);

		// A headshot. On 26.30 the flag is third of the eight after the magnitude (seen in FISH's own hits).
		bool bHead = Stack && Stack->Locals && (CriticalOffset > 0 && NonSharedOffset >= 0 ? Stack->Locals[NonSharedOffset + CriticalOffset] != 0
			: SharedCriticalOffset > 0 ? Stack->Locals[SharedCriticalOffset] != 0 : Fortnite_Version == 26.30 && Stack->Locals[0x36] != 0);

		if (UsesGameBots())
		{
			static int PlaceOffset = FindOffsetStruct("/Script/FortniteGame.AthenaBatchedDamageGameplayCues_Shared", "Location", false);
			GameBots11::OnHit(Pawn, Victim, Stack && Stack->Locals && PlaceOffset >= 0 ? (FVector*)(Stack->Locals + PlaceOffset) : nullptr);
		}

		BotMatch::OnHit(Pawn, Victim);
		if (!FishBots::Shots28::WasCounted(Pawn, Victim))
			FishBots::OnPawnHit(Pawn, Victim, Magnitude, bHead); // Kill credit: 26.x leaves LastHitBy empty.

		if (Fortnite_Version == 26.30 && Stack && Stack->Locals)
			CarCrash26::OnShot(HitActor, *(FVector*)Stack->Locals, Magnitude);

		// The shared part of the message comes first and starts with the place.
		if (!Victim && HasServerFixes() && Stack && Stack->Locals)
			FishBots::Blasts::OnCue(Pawn, *(FVector*)Stack->Locals);

		if (Logged++ < 300)
			LOG_INFO(LogDev, "DamageCue: {} hit {} for {:.1f} (victim health {:.1f}, shield {:.1f}) at {:.3f}", Pawn->GetName(),
				HitActor ? HitActor->GetName() : "?", Magnitude, Victim ? Victim->GetHealth() : -1.f, Victim ? Victim->GetShield() : -1.f,
				UGameplayStatics::GetTimeSeconds(GetWorld()));

		// 26.30: the client shows a number per hit actor in this message, with no check for its own hits. So a doubled
		// number means two hit actors or a doubled magnitude. Offsets from the exe.
		if (Fortnite_Version == 26.30 && Stack && Stack->Locals && Logged <= 300)
		{
			auto Raw = (uint8*)Stack->Locals;
			auto Other = *(UObject**)(Raw + 0x80);
			std::string Flags;

			for (int i = 0x34; i <= 0x3b; ++i)
				Flags += Raw[i] ? '1' : '0';

			LOG_INFO(LogDev, "DamageCue raw: magnitude {:.1f}, second magnitude {:.1f}, second actor {}, flags {}, valid {}.", *(float*)(Raw + 0x30), *(float*)(Raw + 0x70),
				Other ? Other->GetName() : "none", Flags, (int)Raw[0x76]);
		}

		// The game drops damage to a building unless it has ROLE_Authority and bCanBeDamaged. After the bus no hit got
		// through, so show both. (The sweep in TickSprintDoors normally fixes the role before the first hit.)
		if (auto Building = HasServerFixes() ? Cast<ABuildingActor>(HitActor) : nullptr)
		{
			static int BuildingLogged = 0;
			static int CanBeDamagedOffset = Building->GetOffset("bCanBeDamaged", false);
			static auto CanBeDamagedMask = CanBeDamagedOffset != -1 ? GetFieldMask(Building->GetProperty("bCanBeDamaged", false)) : (uint8_t)0;
			bool bFixed = Net26::EnsureAuthority(Building);
			Net26::WatchHit(Building);

			if (BuildingLogged++ < 100)
				LOG_INFO(LogDev, "Building hit: {} role {}, can be damaged {}.", Building->GetName(), bFixed ? "was wrong, fixed" : "ok",
					CanBeDamagedOffset != -1 && Building->ReadBitfieldValue(CanBeDamagedOffset, CanBeDamagedMask));
		}
	}

	auto Controller = Cast<AFortPlayerController>(Pawn->GetController());
	auto CurrentWeapon = Pawn->GetCurrentWeapon();
	auto WorldInventory = Controller ? Controller->GetWorldInventory() : nullptr;

	if (!WorldInventory || !CurrentWeapon)
		return NetMulticast_Athena_BatchedDamageCuesOriginal(Context, Stack, Ret);

	auto AmmoCount = CurrentWeapon->GetAmmoCount();

	WorldInventory->CorrectLoadedAmmo(CurrentWeapon->GetItemEntryGuid(), AmmoCount);

	return NetMulticast_Athena_BatchedDamageCuesOriginal(Context, Stack, Ret);
}

void AFortPawn::MovingEmoteStoppedHook(UObject* Context, FFrame* Stack, void* Ret)
{
	// LOG_INFO(LogDev, "MovingEmoteStoppedHook!");

	auto Pawn = (AFortPawn*)Context;

	static auto bMovingEmoteOffset = Pawn->GetOffset("bMovingEmote", false);

	if (bMovingEmoteOffset != -1)
	{
		static auto bMovingEmoteFieldMask = GetFieldMask(Pawn->GetProperty("bMovingEmote"));
		Pawn->SetBitfieldValue(bMovingEmoteOffset, bMovingEmoteFieldMask, false);
	}

	static auto bMovingEmoteForwardOnlyOffset = Pawn->GetOffset("bMovingEmoteForwardOnly", false);

	if (bMovingEmoteForwardOnlyOffset != -1)
	{
		static auto bMovingEmoteForwardOnlyFieldMask = GetFieldMask(Pawn->GetProperty("bMovingEmoteForwardOnly"));
		Pawn->SetBitfieldValue(bMovingEmoteForwardOnlyOffset, bMovingEmoteForwardOnlyFieldMask, false);
	}

	return MovingEmoteStoppedOriginal(Context, Stack, Ret);
}

UClass* AFortPawn::StaticClass()
{
	static auto Class = FindObject<UClass>("/Script/FortniteGame.FortPawn");
	return Class;
}