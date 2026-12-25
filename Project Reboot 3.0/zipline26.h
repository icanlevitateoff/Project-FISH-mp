#pragma once

// 26.30, the player's side: getting on ziplines and ascenders. The prompt shows, but using it goes through the code all buildings
// share, which only tells the zipline's blueprint. That doesn't listen, and nothing asks the server either. So start the ride
// here, with the game's own function: it then tells the server, which already handles bots that ride.

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "selftest.h"
#include "UObjectArray.h"
#include <string>

namespace Zipline26
{
	constexpr int InterfaceOffset = 0x290; // of the interaction interface in a building
	constexpr int StateOffset = 0x2320; // the pawn's ZiplineState
	constexpr int InitializedOffset = 0xC28;

	inline bool ReadMemory(const void* From, void* To, size_t Size)
	{
		__try
		{
			memcpy(To, From, Size);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// The building behind the interface, or null when that isn't an object.
	inline UObject* GetBuilding(void* Interface)
	{
		auto Object = (UObject*)((uint8*)Interface - InterfaceOffset);
		uint8 Header[0x28]{};

		if (!ReadMemory(Object, Header, sizeof(Header)))
			return nullptr;

		auto Item = GetItemByIndex(Object->InternalIndex);
		return Item && Item->Object == Object ? Object : nullptr;
	}

	inline void Ride(UObject* Zipline)
	{
		static auto BaseClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase");
		static ULONGLONG Last = 0;

		if (!BaseClass || !Zipline->IsA(BaseClass) || GetTickCount64() - Last < 300)
			return;

		Last = GetTickCount64();
		auto Pawn = SelfTest::GetLocalPawn();
		auto Begin = Pawn ? Pawn->FindFunction("BeginZiplining") : nullptr;
		static FLogBudget Budget{ 20 };

		if (!Begin)
		{
			if (Budget.Take())
				LOG_WARN(LogInit, "[Zipline] can't ride {}: pawn {}, function {}.", Zipline->GetName(), Pawn != nullptr, Begin != nullptr);

			return;
		}

		bool* bRiding = (bool*)Pawn + StateOffset + 0x18;

		if (*bRiding)
			return;

		// An ascender is held by its handle. Both may be empty on the long ones.
		int HandleOffset = Zipline->GetOffset("Handle", false);
		auto Handle = HandleOffset != -1 ? Zipline->Get<UObject*>(HandleOffset) : nullptr;
		struct { UObject* Zipline; UObject* SocketComponent; UObject* InteractComponent; uint8 Rest[0x40]; } Params{ Zipline, Handle, Handle };
		Pawn->ProcessEvent(Begin, &Params);

		if (Budget.Take())
			LOG_INFO(LogInit, "[Zipline] {} gets on {} (handle {}, ready {}): riding {}, custom movement mode {}.", Pawn->GetName(), Zipline->GetName(),
				Handle ? Handle->GetName() : "none", (int)*((uint8*)Zipline + InitializedOffset), *bRiding, Hop26::ReadCustomMode(Pawn));
	}

	inline bool(__fastcall* BeginInteractOriginal)(void* Interface, void* Request, void* Third, void* Fourth) = nullptr;

	inline bool __fastcall BeginInteractHook(void* Interface, void* Request, void* Third, void* Fourth)
	{
		bool bResult = BeginInteractOriginal(Interface, Request, Third, Fourth);

		if (auto Building = GetBuilding(Interface))
			Ride(Building);

		return bResult;
	}

	inline void Install()
	{
		auto Address = RvaOnBuild(26.30, 0x7C46044);

		if (!Address)
			return;

		bool bHooked = Hooking::MinHook::Hook((PVOID)Address, (PVOID)BeginInteractHook, (PVOID*)&BeginInteractOriginal, "BeginInteract");
		LOG_INFO(LogInit, "[Zipline] using ziplines: hooked {}.", bHooked);
	}
}
