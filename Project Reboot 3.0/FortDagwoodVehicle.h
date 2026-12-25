#pragma once

#include "FortAthenaVehicle.h"
#include "ActorComponent.h"

class AFortDagwoodVehicle : public AFortAthenaVehicle // AFortAthenaSKMotorVehicle
{
public:
	void SetFuel(float NewFuel)
	{
		// On the car itself, or on one of its components (26.30).
		UObject* Owner = this;
		auto SetFuelFn = this->FindFunction("SetFuel");
		struct { UClass* ComponentClass; TArray<UActorComponent*> ReturnValue; } Components{ FindObject<UClass>(L"/Script/Engine.ActorComponent") };

		if (!SetFuelFn)
		{
			this->ProcessEvent(FindObject<UFunction>(L"/Script/Engine.Actor.K2_GetComponentsByClass"), &Components);

			for (int i = 0; i < Components.ReturnValue.Num() && !SetFuelFn; ++i)
			{
				Owner = (UObject*)Components.ReturnValue.at(i);
				SetFuelFn = Owner ? Owner->FindFunction("SetFuel") : nullptr;
			}

			Components.ReturnValue.Free();
		}

		struct { float NewFuel; uint8 Pad[0x3C]; } Params{ NewFuel };

		if (SetFuelFn && SetFuelFn->GetPropertiesSize() <= (int)sizeof(Params))
			Owner->ProcessEvent(SetFuelFn, &Params);

		static int Logged = 0;

		if (Logged++ < 3)
			LOG_INFO(LogDev, "Vehicles: fuel of {} {}.", this->GetName(), SetFuelFn ? "set through " + Owner->GetName() : "can't be set, so it has what the game gives it");
	}

	static UClass* StaticClass()
	{
		static auto Class = FindObject<UClass>(L"/Script/ValetRuntime.FortDagwoodVehicle");
		return Class;
	}
};