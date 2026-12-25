#pragma once

// 26.30: getting out of a car, and what a car's body stops. Used by the server and by the player's game (console part).
//  - ServerAttemptExitVehicle, which the player's game sends to get out, does nothing in this exe. The function that really takes
//    a player out (ServerOnExitVehicle) works, so call that.
//  - Players, animals and shots go through the living world's cars. What a body stops isn't sent from the server to the players,
//    so both sides look at it, write it down, and make cars solid for players if nothing on them is.

#include "reboot.h"
#include "selftest.h"
#include "GameplayStatics.h"
#include <cmath>
#include <map>
#include <string>

namespace CarBody26
{
	inline bool IsSupported()
	{
		return std::abs(Fortnite_Version - 26.30) < 0.001;
	}

	// The car a player sits in, or null.
	inline AActor* GetCar(UObject* Pawn)
	{
		static auto CarClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");
		static auto AttachFn = FindObject<UFunction>(L"/Script/Engine.Actor.GetAttachParentActor");
		struct { AActor* ReturnValue; uint8 Pad[24]; } Params{};

		if (!Pawn || !CarClass || !AttachFn || AttachFn->GetPropertiesSize() > (int)sizeof(Params))
			return nullptr;

		Pawn->ProcessEvent(AttachFn, &Params);
		return Params.ReturnValue && Params.ReturnValue->IsA(CarClass) ? Params.ReturnValue : nullptr;
	}

	// Server: called for every request of a player's game.
	inline void WatchExit(UObject* Object, UFunction* Function)
	{
		static bool bSupported = IsSupported();
		static UFunction* RequestFn = nullptr;
		static ULONGLONG NextFind = 0;

		if (!bSupported)
			return;

		if (!RequestFn)
		{
			if (GetTickCount64() < NextFind)
				return;

			NextFind = GetTickCount64() + 10000;

			for (auto Class : { L"FortPlayerController", L"FortPlayerControllerGameplay", L"FortPlayerControllerZone", L"FortPlayerControllerAthena" })
			{
				if (!RequestFn)
					RequestFn = FindObject<UFunction>((std::wstring(L"/Script/FortniteGame.") + Class + L".ServerAttemptExitVehicle").c_str());
			}

			if (!RequestFn)
				return;
		}

		if (Function != RequestFn || !Object)
			return;

		auto Pawn = SelfTest::GetObjectProp(Object, "Pawn");
		SelfTest::Params Exit("/Script/FortniteGame.FortPlayerPawn.ServerOnExitVehicle");
		static int Logged = 0;

		if (!Pawn || !Exit.Fn)
			return;

		auto Car = GetCar(Pawn);
		Exit.Set<uint8>("ExitForceBehavior", 2).Call(Pawn); // ForceAlways

		if (Logged++ < 40)
			LOG_INFO(LogDev, "Vehicles: {} asked to get out of {}: the game took them out of {}, now in {}.", Pawn->GetName(), Car ? Car->GetName() : "nothing",
				Exit.Get<UObject*>("ReturnValue", nullptr) ? Exit.Get<UObject*>("ReturnValue", nullptr)->GetName() : "nothing", GetCar(Pawn) ? GetCar(Pawn)->GetName() : "nothing");
	}

	constexpr int PawnChannel = 2;

	// One letter for each of the 32 channels: i(gnores), o(verlaps), b(locks).
	inline std::string GetResponses(UObject* Component)
	{
		SelfTest::Params Response("/Script/Engine.PrimitiveComponent.GetCollisionResponseToChannel");
		std::string Text;

		for (int i = 0; i < 32; ++i)
		{
			Response.Set<uint8>("Channel", i).Call(Component);
			int Value = Response.Get<uint8>("ReturnValue", 3);
			Text += Value > 2 ? '?' : "iob"[Value];
		}

		return Text;
	}

	inline void CheckCar(AActor* Car)
	{
		static std::map<UObject*, int> LoggedOf; // by class
		static auto ComponentsFn = FindObject<UFunction>(L"/Script/Engine.Actor.K2_GetComponentsByClass");
		struct { UClass* ComponentClass; TArray<UObject*> ReturnValue; } Components{ FindObject<UClass>(L"/Script/Engine.PrimitiveComponent") };

		if (!ComponentsFn || !Components.ComponentClass)
			return;

		Car->ProcessEvent(ComponentsFn, &Components);
		bool bLog = LoggedOf[(UObject*)Car->ClassPrivate]++ < 1 && LoggedOf.size() <= 12, bSolid = false;
		auto Root = SelfTest::GetObjectProp(Car, "RootComponent");
		SelfTest::Params Enabled("/Script/Engine.PrimitiveComponent.GetCollisionEnabled"), Profile("/Script/Engine.PrimitiveComponent.GetCollisionProfileName");
		SelfTest::Params ActorEnabled("/Script/Engine.Actor.GetActorEnableCollision");
		ActorEnabled.Call(Car);

		if (bLog)
			LOG_INFO(LogDev, "Car body: {}, collision {}, {} parts.", Car->GetName(), ActorEnabled.Get<bool>("ReturnValue", false), Components.ReturnValue.Num());

		for (int i = 0; i < Components.ReturnValue.Num(); ++i)
		{
			auto Component = Components.ReturnValue.at(i);

			if (!Component || !Enabled.Call(Component))
				continue;

			int Mode = Enabled.Get<uint8>("ReturnValue", 0); // 0 none, 1 query, 2 physics, 3 both

			if (!Mode)
				continue;

			auto Responses = GetResponses(Component);
			bSolid = bSolid || Mode != 2 && Responses[PawnChannel] == 'b';

			if (bLog)
			{
				Profile.Call(Component);
				LOG_INFO(LogDev, "Car body:   {}{}, mode {}, profile {}, {}.", Component->GetName(), Component == Root ? " (root)" : "", Mode, Profile.Get<FName>("ReturnValue").ToString(), Responses);
			}
		}

		Components.ReturnValue.FreeEngine();
		static auto PrimitiveClass = FindObject<UClass>(L"/Script/Engine.PrimitiveComponent");

		if (bSolid || !Root || !Root->IsA(PrimitiveClass))
			return;

		SelfTest::Params SetResponse("/Script/Engine.PrimitiveComponent.SetCollisionResponseToChannel");
		SetResponse.Set<uint8>("Channel", PawnChannel).Set<uint8>("NewResponse", 2).Call(Root);

		if (bLog)
			LOG_INFO(LogDev, "Car body: nothing on {} stopped players, so its body does now: {}.", Car->GetName(), GetResponses(Root));
	}

	// Both sides, any time: looks at each car once, a moment after it's there.
	inline void Tick()
	{
		static bool bOff = !IsSupported() || std::string(GetCommandLineA()).find("-nocarbody") != std::string::npos;
		static ULONGLONG Next = 0;
		static std::map<AActor*, std::pair<int, int>> Seen; // its index, and how often it was seen

		if (bOff || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1500;
		static auto CarClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");

		if (!CarClass || !GetWorld())
			return;

		auto Cars = UGameplayStatics::GetAllActorsOfClass(GetWorld(), CarClass);

		for (int i = 0; i < Cars.Num(); ++i)
		{
			auto Car = Cars.at(i);

			if (!Car)
				continue;

			auto& [Index, Times] = Seen[Car];

			if (Index != Car->InternalIndex)
			{
				Index = Car->InternalIndex;
				Times = 0;
			}

			if (++Times == 2)
				CheckCar(Car);
		}

		Cars.Free();
	}
}
