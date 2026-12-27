#pragma once

// 22.40 and up, the player's game: the minimap is plain blue on 25.30 and 27.11 and it isn't known why. Writes down what the game's
// map manager holds, a while after joining and again during the match, and asks the game to say more about it in its own log.
// Changes nothing. ("[Map view]" lines in console.log)

#include "reboot.h"
#include "selftest.h"
#include "menu26.h"
#include "GameplayStatics.h"
#include "KismetSystemLibrary.h"
#include <string>
#include <unordered_map>

namespace MapView26
{
	inline void Describe(AActor* Manager)
	{
		std::unordered_map<uint64, UObject*> Objects;

		for (int i = 0; ChunkedObjects && i < ChunkedObjects->Num(); ++i)
		{
			if (auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i))
				Objects.emplace((uint64)Object, Object);
		}

		LOG_INFO(LogDev, "[Map view] {}:", Manager->GetFullName());
		int Size = Manager->ClassPrivate->GetPropertiesSize();

		for (UStruct* Class = Manager->ClassPrivate; Class; Class = Class->GetSuperStruct())
		{
			if (((UObject*)Class)->GetName() == "Actor")
				break;

			for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
			{
				auto Line = Menu26::DescribeField((UObject*)Manager, Property, Size, Objects);
				Line.pop_back(); // the line's end
				LOG_INFO(LogDev, "[Map view]   {}", Line);
			}
		}
	}

	inline void TickLocal()
	{
		static ULONGLONG Next = 0, Since = 0;
		static int Times = 0;

		if (!HasServerFixes() || Times >= 2 || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;

		if (!SelfTest::GetLocalPC() || !GetWorld())
			return;

		static auto ManagerClass = FindObject<UClass>(L"/Script/FortniteGame.FortInGameMapManager");

		if (!ManagerClass)
		{
			ManagerClass = FindObject<UClass>(L"/Script/FortniteGame.FortInGameMapManager");
			return;
		}

		auto Managers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ManagerClass);
		auto Manager = Managers.Num() > 0 ? Managers.at(0) : nullptr;
		int Num = Managers.Num();
		Managers.Free();

		if (!Manager) // the main menu has none
		{
			Since = 0;
			return;
		}

		if (!Since)
		{
			Since = GetTickCount64();
			UKismetSystemLibrary::ExecuteConsoleCommand(GetWorld(), L"log LogFortGameUI Verbose", nullptr);
			LOG_INFO(LogDev, "[Map view] {} map managers.", Num);
		}

		if (GetTickCount64() - Since < (Times == 0 ? 15000 : 150000))
			return;

		++Times;
		Describe(Manager);
	}
}
