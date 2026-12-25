#pragma once

// 26.30, the player's side: getting on ziplines and ascenders. The prompt shows, but using it goes through the code all buildings
// share, which only tells the zipline's blueprint. That doesn't listen, and nothing asks the server either. So start the ride
// here, with the game's own function: it then tells the server, which already handles bots that ride.

#include "reboot.h"
#include "ascender26.h"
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

	struct FWeak
	{
		int Index = -1, Serial = 0;
	};

	inline FWeak UsedPart; // what the player pointed at with the last press

	inline UObject* GetWeak(const FWeak& Weak)
	{
		auto Item = Weak.Index >= 0 && Weak.Serial ? GetItemByIndex(Weak.Index) : nullptr;
		return Item && Item->SerialNumber == Weak.Serial ? (UObject*)Item->Object : nullptr;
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

		// The same two the game gives when a bot gets on: the rider's own mesh, which hangs from the line by its hand, and the part of
		// the zipline that was used. Without the mesh the rider's middle is on the line: no handle above them, and an ascender's
		// ride ends at once because the ground is in the way.
		auto Mesh = SelfTest::GetObjectProp(Pawn, "Mesh");
		auto Used = GetWeak(UsedPart);
		struct { UObject* Zipline; UObject* SocketComponent; UObject* InteractComponent; uint8 Rest[0x40]; } Params{ Zipline, Mesh, Used };
		Pawn->ProcessEvent(Begin, &Params);
		double SocketOffset[3]{};
		ReadMemory((uint8*)Pawn + StateOffset + 0x20, SocketOffset, sizeof(SocketOffset));

		if (Budget.Take())
			LOG_INFO(LogInit, "[Zipline] {} gets on {} (by {}, using {}, ready {}): riding {}, custom movement mode {}, hangs {:.0f} {:.0f} {:.0f} from its middle.", Pawn->GetName(), Zipline->GetName(),
				Mesh ? Mesh->GetName() : "nothing", Used ? Used->GetName() : "nothing", (int)*((uint8*)Zipline + InitializedOffset), *bRiding, Hop26::ReadCustomMode(Pawn), SocketOffset[0], SocketOffset[1], SocketOffset[2]);
	}

	inline uint64(__fastcall* PressOriginal)(void* Component, uint64 Kind, void* Third, void* Fourth) = nullptr;

	// The interact key. For an ascender the game gives up before it even asks it, so look at what the player points at ourselves.
	inline uint64 __fastcall PressHook(void* Component, uint64 Kind, void* Third, void* Fourth)
	{
		constexpr int FocusOffset = 0x1C0, FocusActorOffset = 0x114, FocusPartOffset = 0x11C;
		static auto BaseClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase");
		static FLogBudget Budget{ 10 };
		uint8* Focus = nullptr;
		FWeak Actor;
		UObject* Zipline = nullptr;

		if (BaseClass && ReadMemory((uint8*)Component + FocusOffset, &Focus, sizeof(Focus)) && Focus && ReadMemory(Focus + FocusActorOffset, &Actor, sizeof(Actor)))
		{
			auto Object = GetWeak(Actor);
			UsedPart = {};
			ReadMemory(Focus + FocusPartOffset, &UsedPart, sizeof(UsedPart));

			if (Object && Object->IsA(BaseClass))
				Zipline = Object;
		}

		auto Result = PressOriginal(Component, Kind, Third, Fourth);

		if (Zipline)
		{
			if (Budget.Take())
				LOG_INFO(LogInit, "[Zipline] pressed (kind {}) on {}:{}.", (int)Kind, Zipline->GetName(), Ascender26::DescribeLine(Zipline));

			Ride(Zipline);
		}

		return Result;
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
		bool bPress = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x7E041C8), (PVOID)PressHook, (PVOID*)&PressOriginal, "InteractPress");
		LOG_INFO(LogInit, "[Zipline] using ziplines: hooked {}, the key {}.", bHooked, bPress);
	}
}
