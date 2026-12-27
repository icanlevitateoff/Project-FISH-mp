#include "FortPlayerPawn.h"
#include "ascender26.h"
#include "pickup26.h"
#include "oldbuilds.h"
#include <memcury.h>
#include <cmath>
#include "FortPlayerController.h"
#include "FortGadgetItemDefinition.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawnAthena.h"

FFortAthenaLoadout* AFortPlayerPawn::GetCosmeticLoadout()
{
	static auto CosmeticLoadoutOffset = GetOffset("CosmeticLoadout", false);

	if (CosmeticLoadoutOffset == -1)
		CosmeticLoadoutOffset = GetOffset("CustomizationLoadout");

	if (CosmeticLoadoutOffset == -1)
		return nullptr;

	return GetPtr<FFortAthenaLoadout>(CosmeticLoadoutOffset);
}

bool DBNOCheck(AFortPlayerPawn* Pawn, AController* EventInstigator)
{
	bool res = false;

	if (Pawn->IsDBNO())
	{
		if (EventInstigator)
		{
			// idk what this does but this is my interpretation

			auto PlayerState = Cast<AFortPlayerStateAthena>(Pawn->GetPlayerState());
			auto InstigatorPlayerState = Cast<AFortPlayerStateAthena>(EventInstigator->GetPlayerState());

			if (PlayerState && InstigatorPlayerState)
			{
				if (PlayerState->GetTeamIndex() == InstigatorPlayerState->GetTeamIndex())
				{
					res = true;
				}
			}
		}
	}

	return res;
}

void AFortPlayerPawn::ServerReviveFromDBNOHook(AFortPlayerPawn* Pawn, AController* EventInstigator)
{
	LOG_INFO(LogDev, "ServerReviveFromDBNOHook!");
	
	if (!DBNOCheck(Pawn, EventInstigator))
		return;

	auto PlayerController = Cast<AFortPlayerControllerAthena>(Pawn->GetController());

	if (!PlayerController)
		return;

	auto PlayerState = Cast<AFortPlayerState>(PlayerController->GetPlayerState());

	if (!PlayerState)
		return;

	bool IsRevivingSelf = EventInstigator == PlayerController;
	
	/*
	UObject* ReviveGameplayEffect = nullptr;

	if (IsRevivingSelf)
	else
	*/

	PlayerState->EndDBNOAbilities();

	Pawn->SetDBNO(false);
	Pawn->SetHasPlayedDying(false);

	Pawn->SetHealth(30); // TODO Get value from SetByCallerReviveHealth?

	Pawn->OnRep_IsDBNO();

	PlayerController->ClientOnPawnRevived(EventInstigator); // We should call the function that calls this.
	PlayerController->RespawnPlayerAfterDeath(false); // nooo

	if (auto PawnAthena = Cast<AFortPlayerPawnAthena>(Pawn)) // im too lazy to make another hook for fortplayerpawnathena
	{
		if (!PawnAthena->IsDBNO())
		{
			if (auto RevivalStacking = PawnAthena->GetDBNORevivalStacking())
				*RevivalStacking = 0;
		}
	}
}

void AFortPlayerPawn::ServerHandlePickupWithRequestedSwapHook(UObject* Context, FFrame* Stack, void* Ret)
{
	auto Pawn = (AFortPlayerPawn*)Context;
	auto Controller = Cast<AFortPlayerController>(Pawn->GetController());

	if (!Controller)
		return ServerHandlePickupWithRequestedSwapOriginal(Context, Stack, Ret);

	auto Params = Stack->Locals;

	static auto PickupOffset = FindOffsetStruct("/Script/FortniteGame.FortPlayerPawn.ServerHandlePickupWithRequestedSwap", "Pickup");
	static auto SwapOffset = FindOffsetStruct("/Script/FortniteGame.FortPlayerPawn.ServerHandlePickupWithRequestedSwap", "Swap");

	auto Pickup = *(AFortPickup**)(__int64(Params) + PickupOffset);
	auto& Swap = *(FGuid*)(__int64(Params) + SwapOffset);

	// LOG_INFO(LogDev, "Pickup: {}", Pickup->IsValidLowLevel() ? Pickup->GetFullName() : "BadRead");

	if (!Pickup)
		return ServerHandlePickupWithRequestedSwapOriginal(Context, Stack, Ret);

	static auto bPickedUpOffset = Pickup->GetOffset("bPickedUp");

	if (Pickup->Get<bool>(bPickedUpOffset))
	{
		LOG_INFO(LogDev, "Trying to pickup picked up weapon (Swap)?");
		return ServerHandlePickupWithRequestedSwapOriginal(Context, Stack, Ret);
	}

	static auto IncomingPickupsOffset = Pawn->GetOffset("IncomingPickups");
	Pawn->Get<TArray<AFortPickup*>>(IncomingPickupsOffset).Add(Pickup);

	auto PickupLocationData = Pickup->GetPickupLocationData();

	PickupLocationData->SetPickupTarget(Pawn);
	PickupLocationData->GetFlyTime() = 0.40f;
	PickupLocationData->SetItemOwner(Pawn);
	// PickupLocationData->GetStartDirection() = InStartDirection;

	// 26.x: the client's fly-to-player spline starts at LootInitialPosition along StartDirection. Left at zero, the
	// pickup flew off away from the player.
	if (HasServerFixes())
	{
		static int InitialOffset = FindOffsetStruct("/Script/FortniteGame.FortPickupLocationData", "LootInitialPosition", false);
		static int DirectionOffset = FindOffsetStruct("/Script/FortniteGame.FortPickupLocationData", "StartDirection", false);
		auto From = Pickup->GetActorLocation();
		auto To = Pawn->GetActorLocation();
		auto Dir = To - From;
		double Length = std::sqrt((double)Dir.X * Dir.X + (double)Dir.Y * Dir.Y + (double)Dir.Z * Dir.Z);

		if (InitialOffset > 0)
			*(FVector*)(__int64(PickupLocationData) + InitialOffset) = From;

		if (DirectionOffset > 0 && Length > 1.0)
			*(FVector*)(__int64(PickupLocationData) + DirectionOffset) = FVector(Dir.X / Length, Dir.Y / Length, Dir.Z / Length);
	}
	PickupLocationData->GetPickupGuid() = Swap;

	Controller->ShouldTryPickupSwap() = true;

	static auto OnRep_PickupLocationDataFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPickup.OnRep_PickupLocationData");
	Pickup->ProcessEvent(OnRep_PickupLocationDataFn);

	Pickup->Get<bool>(bPickedUpOffset) = true;

	static auto OnRep_bPickedUpFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPickup.OnRep_bPickedUp");
	Pickup->ProcessEvent(OnRep_bPickedUpFn);

	return ServerHandlePickupWithRequestedSwapOriginal(Context, Stack, Ret);
}

void AFortPlayerPawn::ServerChoosePart(EFortCustomPartType Part, UObject* ChosenCharacterPart)
{
	static auto fn = FindObject<UFunction>(L"/Script/FortniteGame.FortPlayerPawn.ServerChoosePart");

	struct
	{
		EFortCustomPartType                   Part;                                                     // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
		UObject* ChosenCharacterPart;                                      // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
	} AFortPlayerPawn_ServerChoosePart_Params{Part, ChosenCharacterPart};

	this->ProcessEvent(fn, &AFortPlayerPawn_ServerChoosePart_Params);
}

void AFortPlayerPawn::ForceLaunchPlayerZipline() // Thanks android
{
	float ZiplineJumpDampening = -0.5f;
	float ZiplineJumpStrength = 1500.f;

	static auto CharacterMovementOffset = GetOffset("CharacterMovement");
	auto CharacterMovement = this->Get(CharacterMovementOffset);

	static auto VelocityOffset = CharacterMovement->GetOffset("Velocity");
	auto& v23 = CharacterMovement->Get<FVector>(VelocityOffset);
	//v23.X = abs(v23.X);
	//v23.Y = abs(v23.Y);

	FVector v21 = { -750, -750, ZiplineJumpStrength };

	if (ZiplineJumpDampening * v23.X >= -750.f)
		v21.X = fminf(ZiplineJumpDampening * v23.X, 750);

	if (ZiplineJumpDampening * v23.Y >= -750.f)
		v21.Y = fminf(ZiplineJumpDampening * v23.Y, 750);

	// todo check if in vehicle

	static auto LaunchCharacterFn = FindObject<UFunction>("/Script/Engine.Character.LaunchCharacter");

	struct
	{
		FVector                                     LaunchVelocity;                                           // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
		bool                                               bXYOverride;                                              // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
		bool                                               bZOverride;                                               // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
	} ACharacter_LaunchCharacter_Params{ v21, false, false };
	ProcessEvent(LaunchCharacterFn, &ACharacter_LaunchCharacter_Params);
}

AActor* AFortPlayerPawn::ServerOnExitVehicle(ETryExitVehicleBehavior ExitForceBehavior)
{
	static auto ServerOnExitVehicleFn = FindObject<UFunction>("/Script/FortniteGame.FortPlayerPawn.ServerOnExitVehicle");
	struct 
	{
		ETryExitVehicleBehavior                            ExitForceBehavior;                                        // (Parm, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
		AActor* ReturnValue;                                              // (Parm, OutParm, ZeroConstructor, ReturnParm, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
	} AFortPlayerPawn_ServerOnExitVehicle_Params{ExitForceBehavior};
	
	this->ProcessEvent(ServerOnExitVehicleFn, &AFortPlayerPawn_ServerOnExitVehicle_Params);

	return AFortPlayerPawn_ServerOnExitVehicle_Params.ReturnValue;
}

AFortAthenaVehicle* AFortPlayerPawn::GetVehicle() // hm should we call the reflecterd function?
{
	static auto VehicleStateLocalOffset = this->GetOffset("VehicleStateLocal", false);
	static auto VehicleOffset = FindOffsetStruct("/Script/FortniteGame.VehiclePawnState", "Vehicle", false);

	if (VehicleStateLocalOffset == -1 || VehicleOffset == -1) // 26.x moved vehicle state elsewhere
		return nullptr;

	return Cast<AFortAthenaVehicle>(*(AActor**)(__int64(this->GetPtr<__int64>(VehicleStateLocalOffset)) + VehicleOffset));
}

UFortWeaponItemDefinition* AFortPlayerPawn::GetVehicleWeaponDefinition(AFortAthenaVehicle* Vehicle)
{
	if (!Vehicle)
		return nullptr;

	return Vehicle->GetVehicleWeaponForSeat(Vehicle->FindSeatIndex(this));
}

void AFortPlayerPawn::UnEquipVehicleWeaponDefinition(UFortWeaponItemDefinition* VehicleWeaponDefinition)
{
	if (!VehicleWeaponDefinition)
		return;

	auto PlayerController = Cast<AFortPlayerController>(GetController());

	if (!PlayerController)
		return;

	auto WorldInventory = PlayerController->GetWorldInventory();

	if (!WorldInventory)
		return;

	auto VehicleInstance = WorldInventory->FindItemInstance(VehicleWeaponDefinition);

	if (!VehicleInstance)
		return;

	bool bShouldUpdate = false;
	WorldInventory->RemoveItem(VehicleInstance->GetItemEntry()->GetItemGuid(), &bShouldUpdate, VehicleInstance->GetItemEntry()->GetCount(), true);

	if (bShouldUpdate)
		WorldInventory->Update();

	auto Before = WeaponBeforeVehicle.find(PlayerController);
	auto LastItemInstance = Before != WeaponBeforeVehicle.end() ? WorldInventory->FindItemInstance(Before->second) : nullptr;

	if (Before != WeaponBeforeVehicle.end())
		WeaponBeforeVehicle.erase(Before);

	if (!LastItemInstance)
		LastItemInstance = WorldInventory->GetPickaxeInstance();

	if (!LastItemInstance)
		return;

	PlayerController->ServerExecuteInventoryItemHook(PlayerController, LastItemInstance->GetItemEntry()->GetItemGuid());
	PlayerController->ClientEquipItem(LastItemInstance->GetItemEntry()->GetItemGuid(), true);
}

void AFortPlayerPawn::StartGhostModeExitHook(UObject* Context, FFrame* Stack, void* Ret)
{
	LOG_INFO(LogDev, __FUNCTION__);

	auto Pawn = (AFortPlayerPawn*)Context;

	auto Controller = Cast<AFortPlayerController>(Pawn->GetController());

	if (!Controller)
		return;

	auto WorldInventory = Controller->GetWorldInventory();

	auto SpookyMistItemDefinition = FindObject<UFortGadgetItemDefinition>("/Game/Athena/Items/Gameplay/SpookyMist/AGID_SpookyMist.AGID_SpookyMist");
	auto SpookyMistInstance = WorldInventory->FindItemInstance(SpookyMistItemDefinition);

	if (SpookyMistInstance)
	{
		bool bShouldUpdate = false;
		WorldInventory->RemoveItem(SpookyMistInstance->GetItemEntry()->GetItemGuid(), &bShouldUpdate, 1, true);

		if (bShouldUpdate)
			WorldInventory->Update();

		Controller->ApplyCosmeticLoadout();
	}

	return StartGhostModeExitOriginal(Context, Stack, Ret);
}

AActor* AFortPlayerPawn::ServerOnExitVehicleHook(AFortPlayerPawn* PlayerPawn, ETryExitVehicleBehavior ExitForceBehavior)
{
	auto Vehicle = PlayerPawn->GetVehicle();
	auto VehicleWeaponDefinition = PlayerPawn->GetVehicleWeaponDefinition(Vehicle);
	LOG_INFO(LogDev, "[Leave] {} VehicleWeaponDefinition: {}", __int64(Vehicle), VehicleWeaponDefinition ? VehicleWeaponDefinition->GetFullName() : "BadRead");
	PlayerPawn->UnEquipVehicleWeaponDefinition(VehicleWeaponDefinition);
	OldBuilds::OnExit(PlayerPawn);

	return ServerOnExitVehicleOriginal(PlayerPawn, ExitForceBehavior);
}

void AFortPlayerPawn::ServerSendZiplineStateHook(AFortPlayerPawn* Pawn, FZiplinePawnState InZiplineState)
{
	static auto ZiplineStateOffset = Pawn->GetOffset("ZiplineState");

	auto PawnZiplineState = Pawn->GetPtr<__int64>(ZiplineStateOffset);

	static auto AuthoritativeValueOffset = FindOffsetStruct("/Script/FortniteGame.ZiplinePawnState", "AuthoritativeValue");

	int NewValue = *(int*)(__int64(&InZiplineState) + AuthoritativeValueOffset), OldValue = *(int*)(__int64(PawnZiplineState) + AuthoritativeValueOffset);

	if (HasServerFixes())
		LOG_INFO(LogDev, "Zipline: {} sent a state (value {}, ours {}).", Pawn->GetName(), NewValue, OldValue);

	uint8 PreviousState[0x100]{};
	memcpy(PreviousState, PawnZiplineState, (std::min)((int)sizeof(PreviousState), FindObject<UStruct>("/Script/FortniteGame.ZiplinePawnState")->GetPropertiesSize()));

	// 26.x only counts up at the end of a ride, so the start of one comes with the value we already have.
	if (NewValue > OldValue || (HasServerFixes() && NewValue == OldValue))
	{
		static auto ZiplinePawnStateStruct = FindObject<UStruct>("/Script/FortniteGame.ZiplinePawnState");
		static auto ZiplinePawnStateSize = ZiplinePawnStateStruct->GetPropertiesSize();

		CopyStruct(PawnZiplineState, &InZiplineState, ZiplinePawnStateSize);

		static auto bIsZipliningOffset = FindOffsetStruct("/Script/FortniteGame.ZiplinePawnState", "bIsZiplining");
		static auto bJumpedOffset = FindOffsetStruct("/Script/FortniteGame.ZiplinePawnState", "bJumped");

		if (!(*(bool*)(__int64(PawnZiplineState) + bIsZipliningOffset)))
		{
			if ((*(bool*)(__int64(PawnZiplineState) + bJumpedOffset)))
			{
				Pawn->ForceLaunchPlayerZipline();
			}
		}
	}

	static void (*OnRep_ZiplineState)(AFortPlayerPawn* Pawn, void* PreviousState) = decltype(OnRep_ZiplineState)(Addresses::OnRep_ZiplineState);

	if (OnRep_ZiplineState)
		OnRep_ZiplineState(Pawn, PreviousState);

	Ascender26::TellHandle(Pawn);
}

void AFortPlayerPawn::ServerHandlePickupHook(AFortPlayerPawn* Pawn, AFortPickup* Pickup, float InFlyTime, FVector InStartDirection, bool bPlayPickupSound)
{
	if (!Pickup)
		return;

	static auto bPickedUpOffset = Pickup->GetOffset("bPickedUp");

	// LOG_INFO(LogDev, "InFlyTime: {}", InFlyTime);

	if (Pickup->Get<bool>(bPickedUpOffset))
	{
		LOG_INFO(LogDev, "Trying to pickup picked up weapon?");
		return;
	}

	auto PlayerControllerAthena = Cast<AFortPlayerControllerAthena>(Pawn->GetController());

	if (PlayerControllerAthena && PlayerControllerAthena->IsInGhostMode())
		return;

	static auto IncomingPickupsOffset = Pawn->GetOffset("IncomingPickups");
	Pawn->Get<TArray<AFortPickup*>>(IncomingPickupsOffset).Add(Pickup);

	auto PickupLocationData = Pickup->GetPickupLocationData();

	PickupLocationData->SetPickupTarget(Pawn);
	PickupLocationData->GetFlyTime() = HasServerFixes() && InFlyTime > 0.05f ? InFlyTime : 0.40f;
	PickupLocationData->SetItemOwner(Pawn);
	// PickupLocationData->GetStartDirection() = InStartDirection;

	// 26.x: the client's fly-to-player spline starts at LootInitialPosition along StartDirection. Left at zero, the
	// pickup flew off away from the player. Use the client's own start direction when it sent one.
	if (HasServerFixes())
	{
		static int InitialOffset = FindOffsetStruct("/Script/FortniteGame.FortPickupLocationData", "LootInitialPosition", false);
		static int DirectionOffset = FindOffsetStruct("/Script/FortniteGame.FortPickupLocationData", "StartDirection", false);
		auto From = Pickup->GetActorLocation();
		FVector Dir = InStartDirection;
		double Length = std::sqrt((double)Dir.X * Dir.X + (double)Dir.Y * Dir.Y + (double)Dir.Z * Dir.Z);

		if (Length < 0.01)
		{
			auto To = Pawn->GetActorLocation();
			Dir = To - From;
			Length = std::sqrt((double)Dir.X * Dir.X + (double)Dir.Y * Dir.Y + (double)Dir.Z * Dir.Z);
		}

		if (InitialOffset > 0)
			*(FVector*)(__int64(PickupLocationData) + InitialOffset) = From;

		if (DirectionOffset > 0 && Length > 0.01)
			*(FVector*)(__int64(PickupLocationData) + DirectionOffset) = FVector(Dir.X / Length, Dir.Y / Length, Dir.Z / Length);
	}

	PickupLocationData->GetPickupGuid() = Pawn->GetCurrentWeapon() ? Pawn->GetCurrentWeapon()->GetItemEntryGuid() : FGuid();

	// What the client asked to swap, if we have it. Its held weapon and ours aren't always the same one.
	if (Pickup26::RequestedSwap != FGuid() && PlayerControllerAthena && PlayerControllerAthena->GetWorldInventory())
	{
		static FLogBudget Budget{ 60 };
		auto Wanted = PlayerControllerAthena->GetWorldInventory()->FindItemInstance(Pickup26::RequestedSwap);
		auto Held = PlayerControllerAthena->GetWorldInventory()->FindItemInstance(PickupLocationData->GetPickupGuid());

		if ((Wanted != Held || !Wanted) && Budget.Take())
		{
			LOG_INFO(LogDev, "Pickup: the client swaps {}, the server has {} in hand.", Wanted ? Wanted->GetItemEntry()->GetItemDefinition()->GetName() : "something unknown",
				Held ? Held->GetItemEntry()->GetItemDefinition()->GetName() : "nothing");
		}

		if (Wanted)
			PickupLocationData->GetPickupGuid() = Pickup26::RequestedSwap;
	}

	bool bFlightStarted = false;

	// 26.30: the fly-to-player spline (PickupTargetPawn, TargetSplineEndLocation) is native state that only the game's
	// own AFortPickup::SetPickupTarget (RVA 0x8394684) fills in. Without it the spline has no end and the pickup flies
	// off. It returns early once bPickedUp is set, so call it before that. (0x79C404C is a wrapper for another class:
	// calling it crashed.) Guarded: a crash inside turns the call off for the rest of the match.
	if (Fortnite_Version >= 26)
	{
		static auto SetPickupTarget = std::abs(Fortnite_Version - 26.30) < 0.001 ? (Pickup26::SetPickupTargetFn)(__int64(GetModuleHandleW(0)) + 0x8394684) : nullptr;

		if (SetPickupTarget)
		{
			static int DirectionOffset = FindOffsetStruct("/Script/FortniteGame.FortPickupLocationData", "StartDirection", false);
			FVector Direction = DirectionOffset > 0 ? *(FVector*)(__int64(PickupLocationData) + DirectionOffset) : FVector();

			if (Pickup26::TryCall(SetPickupTarget, Pickup, Pawn, PickupLocationData->GetFlyTime(), &Direction))
			{
				bFlightStarted = true;
				Pickup->ForceNetUpdate(); // Get the flight's first frame to the client now.
				static int Logged = 0;

				if (Logged++ < 5)
					LOG_INFO(LogDev, "Pickup: SetPickupTarget called for {}.", Pickup->GetName());
			}
			else
			{
				LOG_WARN(LogDev, "Pickup: SetPickupTarget crashed, not calling it again.");
				SetPickupTarget = nullptr;
			}
		}
	}

	static auto OnRep_PickupLocationDataFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPickup.OnRep_PickupLocationData");
	Pickup->ProcessEvent(OnRep_PickupLocationDataFn);

	Pickup->Get<bool>(bPickedUpOffset) = true;

	static auto OnRep_bPickedUpFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPickup.OnRep_bPickedUp");
	Pickup->ProcessEvent(OnRep_bPickedUpFn);

	// 26.x: the server-side fly-to-player animation sends the pickup off in the wrong direction and it never lands
	// (FISH, 2026-12-20), so give the item right away and remove the pickup once the animation has played.
	// 26.30 with the game's own flight started: the game gives the item when the pickup reaches the player
	// (FinishedTargetSpline -> CompletePickupAnimation). Pickup26 gives it anyway if that hasn't happened shortly
	// after the fly time.
	if (Fortnite_Version >= 26 && bFlightStarted)
	{
		Pickup26::GiveLater(Pickup, PickupLocationData->GetFlyTime() + 1.0f);
	}
	else if (Pickup26::IsOn())
	{
		auto Def = Pickup->GetPrimaryPickupItemEntry() ? Pickup->GetPrimaryPickupItemEntry()->GetItemDefinition() : nullptr;
		LOG_INFO(LogDev, "Pickup: giving {} x{} right away.", Def ? Def->GetName() : "null", Pickup->GetPrimaryPickupItemEntry() ? Pickup->GetPrimaryPickupItemEntry()->GetCount() : 0);
		AFortPickup::CompletePickupAnimationHook(Pickup);
		// Keep PickupTarget on the pawn so the client's animation flies to the player (nulling it sent the item
		// nowhere). Pickup26 remembers it was given, so a later landing won't give it twice.
		Pickup26::MarkGiven(Pickup);
		Pickup26::DestroyLater(Pickup, PickupLocationData->GetFlyTime() + 0.3f); // After the fly-to-player animation has played on the client.
	}
  }

void AFortPlayerPawn::ServerHandlePickupInfoHook(AFortPlayerPawn* Pawn, AFortPickup* Pickup, __int64 Params)
{
	// The client sends the fly time and start direction it animates with in FFortPickupRequestInfo. Pass them on, so
	// the server's PickupLocationData (which the client then replays) matches what the client expects.
	static const char* Struct = "/Script/FortniteGame.FortPickupRequestInfo";
	static int DirectionOffset = FindOffsetStruct(Struct, "Direction", false);
	static int FlyTimeOffset = FindOffsetStruct(Struct, "FlyTime", false);
	static bool bLoggedLayout = false;

	if (!bLoggedLayout)
	{
		bLoggedLayout = true;
		LOG_INFO(LogDev, "PickupRequestInfo layout: Direction 0x{:x}, FlyTime 0x{:x}.", DirectionOffset, FlyTimeOffset);
	}

	FVector Direction{};
	float FlyTime = 0.40f;

	if (Params && DirectionOffset > 0)
		Direction = *(FVector*)(Params + DirectionOffset);

	if (Params && FlyTimeOffset > 0)
	{
		float Sent = *(float*)(Params + FlyTimeOffset);

		if (Sent > 0.05f && Sent < 3.f)
			FlyTime = Sent;
	}

	static int Logged = 0;

	if (Logged++ < 10)
	{
		auto From = Pickup ? Pickup->GetActorLocation() : FVector();
		auto To = Pawn->GetActorLocation();
		LOG_INFO(LogDev, "ServerHandlePickupInfo: dir ({:.2f} {:.2f} {:.2f}) fly {:.2f}, pickup at ({:.0f} {:.0f} {:.0f}), pawn at ({:.0f} {:.0f} {:.0f}).",
			(double)Direction.X, (double)Direction.Y, (double)Direction.Z, FlyTime, (double)From.X, (double)From.Y, (double)From.Z, (double)To.X, (double)To.Y, (double)To.Z);
	}

	static int SwapOffset = FindOffsetStruct(Struct, "SwapWithItem", false);
	Pickup26::RequestedSwap = Params && SwapOffset >= 0 ? *(FGuid*)(Params + SwapOffset) : FGuid();
	ServerHandlePickupHook(Pawn, Pickup, FlyTime, Direction, false);
	Pickup26::RequestedSwap = FGuid();
}

UClass* AFortPlayerPawn::StaticClass()
{
	static auto Class = FindObject<UClass>("/Script/FortniteGame.FortPlayerPawn");
	return Class;
}