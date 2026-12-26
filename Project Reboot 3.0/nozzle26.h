#pragma once

// 26.30, server: the gas pump's nozzle in the player's hand. The pump's blueprint makes the nozzle and its hose, but the function that
// should put it in the hand (FortHeldObjectComponent.PickupHeldObject) is empty in this exe. So do that here, and fill the car the
// player holds it to. (-nonozzle turns it off; a pump then fills the nearest car, see gaspump26.h.)

#include "reboot.h"
#include "fishbots.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerPawn.h"
#include "carbody26.h"
#include "gaspump26.h"
#include "hidingprop26.h"
#include "hooking.h"
#include "KismetStringLibrary.h"
#include "vehicles26.h"
#include <cmath>
#include <map>
#include <string>

namespace Nozzle26
{
	constexpr const char* ItemPath = "/Game/Athena/Items/Weapons/Prototype/PetrolPump/WID_Petrol_Pump.WID_Petrol_Pump";
	constexpr double HoseLength = 1100.0, FillReach = 420.0; // cm: from the pump, and from the player to the middle of the car
	constexpr int StateOffset = 0x269;                       // HeldObjectState in the component: 0 unheld, 1 held

	struct FHolder
	{
		AFortPlayerPawn* Pawn = nullptr;
		AActor *Pump = nullptr, *Held = nullptr;
		int ControllerIndex = -1, PawnIndex = -1, PumpIndex = -1, HeldIndex = -1;
		ULONGLONG Since = 0, NextFill = 0, AwaySince = 0;
		int Asked = 0; // how often the player's game was told to take it in hand
		float Given = 0.f;
		bool bTold = false;
	};

	inline std::map<AFortPlayerControllerAthena*, FHolder> Holders;
	inline bool bPicking = false; // the pump's script runs for us right now
	inline UObject* Picked = nullptr;
	inline void(*PickupOriginal)(UObject* Component, FFrame* Stack, void* Ret) = nullptr;

	inline void PickupHook(UObject* Component, FFrame* Stack, void* Ret)
	{
		PickupOriginal(Component, Stack, Ret); // does nothing, but reads the parameters off the script

		if (bPicking)
			Picked = Component;
	}

	inline UFortItemDefinition* GetItem()
	{
		static UObject* Item = nullptr;
		static bool bTried = false;

		if (!bTried)
		{
			bTried = true;
			static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponItemDefinition");
			Item = LoadObject(std::string(ItemPath), Class);

			if (Item)
				Item->AddToRoot();
			else
				LOG_WARN(LogDev, "Nozzle: {} isn't there.", ItemPath);
		}

		return (UFortItemDefinition*)Item;
	}

	inline bool IsStill(AActor* Actor, int Index)
	{
		return Actor && GetObjectByIndex(Index) == Actor && !Actor->IsActorBeingDestroyed();
	}

	inline void PutBack(AFortPlayerControllerAthena* Controller, FHolder& Holder, const char* Why)
	{
		LOG_INFO(LogDev, "Nozzle: {} puts it back after {} ms ({}), {:.0f} fuel given.", Controller->GetName(), GetTickCount64() - Holder.Since, Why, Holder.Given);

		if (auto Inventory = Controller->GetWorldInventory())
		{
			if (auto Item = GetItem() ? Inventory->FindItemInstance(GetItem()) : nullptr)
			{
				bool bShouldUpdate = false;
				Inventory->RemoveItem(Item->GetItemEntry()->GetItemGuid(), &bShouldUpdate, 1, true);
				Inventory->Update();
			}
		}

		if (IsStill(Holder.Pump, Holder.PumpIndex))
		{
			if (auto Remove = Holder.Pump->FindFunction("RemovePumpHandleAndDetachCable"); Remove && ((UStruct*)Remove)->GetPropertiesSize() <= 0x400)
			{
				uint8 Params[0x400]{};
				Holder.Pump->ProcessEvent(Remove, Params);
			}
		}

		if (IsStill(Holder.Held, Holder.HeldIndex))
			Holder.Held->K2_DestroyActor();
	}

	inline bool RunScript(AActor* Pump, AFortPlayerPawn* Pawn)
	{
		struct FContext { AActor* Pump; AFortPlayerPawn* Pawn; } Context{ Pump, Pawn };
		void* Address = nullptr;
		Picked = nullptr;
		bPicking = true;

		bool bRan = FishBots::RunGuarded([](void* Raw) {
			auto Context = (FContext*)Raw;
			auto Interact = Context->Pump->FindFunction("BlueprintOnInteract");
			uint8 Params[0x100]{};
			*(AFortPlayerPawn**)Params = Context->Pawn; // InteractingPawn comes first

			if (Interact && ((UStruct*)Interact)->GetPropertiesSize() <= (int)sizeof(Params))
				Context->Pump->ProcessEvent(Interact, Params);
		}, &Context, &Address);

		bPicking = false;

		if (!bRan)
			LOG_ERROR(LogDev, "Nozzle: the pump's script crashed at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));

		return bRan;
	}

	// A player uses something. True if it was a pump and the nozzle went into or out of their hand.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Actor)
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-nonozzle") != std::string::npos;

		if (bOff || !Actor || !GasPump26::IsPump(Actor))
			return false;

		if (auto Known = Holders.find(Controller); Known != Holders.end())
		{
			PutBack(Controller, Known->second, "used the pump again");
			Holders.erase(Known);
			return true;
		}

		static bool bHooked = false;

		if (!bHooked)
		{
			bHooked = true;
			auto Pickup = FindObject<UFunction>(L"/Script/FortniteGame.FortHeldObjectComponent.PickupHeldObject");
			bool bDone = Hooking::MinHook::Hook(FindObject(L"/Script/FortniteGame.Default__FortHeldObjectComponent"), Pickup, (void*)PickupHook, (void**)&PickupOriginal, false, true);
			bOff = !bDone || !GetItem();

			if (bOff)
			{
				LOG_WARN(LogDev, "Nozzle: off, hooked {}.", bDone);
				return false;
			}
		}

		auto Pawn = Cast<AFortPlayerPawn>(Controller->GetPawn());
		auto Inventory = Controller->GetWorldInventory();

		if (!Pawn || !Inventory)
			return false;

		if (!RunScript(Actor, Pawn))
		{
			bOff = true;
			return false;
		}

		static FishBots::FnCall GetOwner("/Script/Engine.ActorComponent.GetOwner"), Attach("/Script/Engine.Actor.K2_AttachToComponent");
		auto Held = Picked && GetOwner.Reset().Call(Picked) ? GetOwner.Get<AActor*>("ReturnValue", nullptr) : nullptr;

		if (!Held)
		{
			LOG_INFO(LogDev, "Nozzle: the pump's script made none, so it fills the nearest car.");
			return false;
		}

		FHolder Holder;
		Holder.Pawn = Pawn;
		Holder.Pump = Actor;
		Holder.Held = Held;
		Holder.ControllerIndex = Controller->InternalIndex;
		Holder.PawnIndex = Pawn->InternalIndex;
		Holder.PumpIndex = Actor->InternalIndex;
		Holder.HeldIndex = Held->InternalIndex;
		Holder.Since = GetTickCount64();
		*((uint8*)Picked + StateOffset) = 1;

		// In the hand, so that the hose follows.
		auto Mesh = SelfTest::GetObjectProp(Pawn, "Mesh");
		static int Socket = UKismetStringLibrary::Conv_StringToName(L"weapon_r").ComparisonIndex.Value; // 4 bytes in 26.30
		Attach.Reset().Set<UObject*>("Parent", Mesh).Set<int>("SocketName", Socket).Set<uint8>("LocationRule", 2).Set<uint8>("RotationRule", 2).Set<uint8>("ScaleRule", 1);

		if (Mesh)
			Attach.Call(Held); // 2: snap to it, 1: keep its size

		bool bShouldUpdate = false;
		Inventory->AddItem(GetItem(), &bShouldUpdate, 1, 100);
		Inventory->Update();

		// Look it up again: the item that AddItem returns isn't known by its own id any more after the update (17:28 on 26 December),
		// so the nozzle never came into the hand.
		auto Item = Inventory->FindItemInstance(GetItem());

		if (Item)
			AFortPlayerController::ServerExecuteInventoryItemHook(Controller, Item->GetItemEntry()->GetItemGuid());

		Held->ForceNetUpdate();
		Actor->ForceNetUpdate();
		auto Weapon = Pawn->GetCurrentWeapon();
		LOG_INFO(LogDev, "Nozzle: {} takes {} from {}, item {}, in hand: {}.", Controller->GetName(), Held->GetName(), Actor->GetName(), Item != nullptr, Weapon ? Weapon->GetName() : "nothing");
		Holders[Controller] = Holder;
		return true;
	}

	// Fills the car right in front of the player.
	inline void Fill(FHolder& Holder)
	{
		static FishBots::FnCall SetFuel("/Script/FortniteGame.FortVehicleFuelComponent.SetFuel");
		auto At = Holder.Pawn->GetActorLocation();
		double Yaw = Holder.Pawn->GetActorRotation().Yaw * 3.14159265358979 / 180.0, Best = FillReach;
		AActor* Car = nullptr;
		UObject* Tank = nullptr;
		auto Cars = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortAthenaVehicle::StaticClass());

		for (int i = 0; i < Cars.Num(); ++i)
		{
			auto Other = Cars.at(i);

			if (!Other || Other->IsActorBeingDestroyed())
				continue;

			auto To = Other->GetActorLocation();
			double Distance = Vehicles26::Distance(At, To), Ahead = (To.X - At.X) * std::cos(Yaw) + (To.Y - At.Y) * std::sin(Yaw);

			if (Distance >= Best || Ahead < 0)
				continue;

			if (auto Found = GasPump26::GetTank(Other))
			{
				Car = Other;
				Tank = Found;
				Best = Distance;
			}
		}

		Cars.Free();

		if (!Car)
			return;

		float Before = GasPump26::GetFuel(Tank);
		SetFuel.Reset().Set<float>("NewFuel", Before + GasPump26::FuelPerStep).Call(Tank);
		float Now = GasPump26::GetFuel(Tank);

		if (Now <= Before)
			return;

		Holder.Given += Now - Before;

		if (!Holder.bTold)
		{
			Holder.bTold = true;
			LOG_INFO(LogDev, "Nozzle: fills {} from {:.0f}.", Car->GetName(), Before);
		}
	}

	inline bool IsOver(AFortPlayerControllerAthena* Controller, FHolder& Holder)
	{
		auto Time = GetTickCount64();
		const char* Why = nullptr;

		if (!IsStill(Holder.Pawn, Holder.PawnIndex) || (AActor*)Controller->GetPawn() != Holder.Pawn)
			Why = "not on foot any more";
		else if (!IsStill(Holder.Pump, Holder.PumpIndex))
			Why = "the pump is gone";
		else if (Vehicles26::Distance(Holder.Pawn->GetActorLocation(), Holder.Pump->GetActorLocation()) > HoseLength)
			Why = "too far away";
		else if (CarBody26::GetCar(Holder.Pawn))
			Why = "got into a car";
		else
		{
			auto Inventory = Controller->GetWorldInventory();
			auto Item = Inventory ? Inventory->FindItemInstance(GetItem()) : nullptr;
			auto Weapon = Holder.Pawn->GetCurrentWeapon();
			bool bInHand = Item && Weapon && Weapon->GetItemEntryGuid() == Item->GetItemEntry()->GetItemGuid();

			// Its game has to know the item before it can hold it, so tell it a moment later, and once more to be sure.
			if (Item && Holder.Asked < 2 && Time - Holder.Since > (Holder.Asked ? 900 : 300))
			{
				++Holder.Asked;
				LOG_INFO(LogDev, "Nozzle: after {} ms in hand: {}.", Time - Holder.Since, Weapon ? Weapon->GetName() : "nothing");

				if (!bInHand)
					AFortPlayerController::ServerExecuteInventoryItemHook(Controller, Item->GetItemEntry()->GetItemGuid());

				Controller->ClientEquipItem(Item->GetItemEntry()->GetItemGuid(), true);
			}

			if (bInHand || Time - Holder.Since < 2000)
				Holder.AwaySince = 0;
			else if (!Holder.AwaySince)
				Holder.AwaySince = Time;
			else if (Time - Holder.AwaySince > 500)
				Why = Item ? "took something else in hand" : "dropped it";
		}

		if (Why)
		{
			PutBack(Controller, Holder, Why);
			return true;
		}

		if (Time >= Holder.NextFill)
		{
			Holder.NextFill = Time + GasPump26::StepTime;
			Fill(Holder);
		}

		return false;
	}

	inline void TickUnguarded()
	{
		for (auto It = Holders.begin(); It != Holders.end();)
		{
			bool bGone = GetObjectByIndex(It->second.ControllerIndex) != It->first;

			if (bGone || IsOver(It->first, It->second))
				It = Holders.erase(It);
			else
				++It;
		}
	}

	inline void Tick()
	{
		void* Address = nullptr;

		if (Holders.empty())
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			Holders.clear();
			LOG_ERROR(LogDev, "Nozzle: caught a crash at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
