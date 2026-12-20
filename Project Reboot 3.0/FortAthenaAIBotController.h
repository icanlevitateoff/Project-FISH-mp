#pragma once

#include "reboot.h"
#include "AIController.h"

class AFortAthenaAIBotController : public AAIController
{
public:
	static UClass* StaticClass()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAIBotController") ? FindObject<UClass>(L"/Script/FortniteGame.FortAthenaAIBotController") : FindObject<UClass>(L"/Script/FortniteAI.FortAthenaAIBotController"); // Moved to the FortniteAI module in later seasons.
		return Class;
	}
};