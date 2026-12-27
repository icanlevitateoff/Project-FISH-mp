#pragma once

// 26.30 and 25.30, the player's side: getting on ziplines and ascenders. The prompt shows, but using it goes through the code all buildings
// share, which only tells the zipline's blueprint. That doesn't listen, and nothing asks the server either. So start the ride
// here, with the game's own function: it then tells the server, which already handles bots that ride.

#include "reboot.h"
#include "ascender26.h"
#include "finder.h"
#include "hidingprop26.h"
#include "hooking.h"
#include "selftest.h"
#include "UObjectArray.h"
#include <string>

namespace Zipline26
{
	constexpr int InterfaceOffset = 0x290; // of the interaction interface in a building
	inline int GetStateOffset() { return Fortnite_Version < 26 ? 0x22B0 : 0x2320; } // the pawn's ZiplineState; the same inside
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

		bool* bRiding = (bool*)Pawn + GetStateOffset() + 0x18;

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
		ReadMemory((uint8*)Pawn + GetStateOffset() + 0x20, SocketOffset, sizeof(SocketOffset));

		if (Budget.Take())
			LOG_INFO(LogInit, "[Zipline] {} gets on {} (by {}, using {}, ready {}): riding {}, custom movement mode {}, hangs {:.0f} {:.0f} {:.0f} from its middle.", Pawn->GetName(), Zipline->GetName(),
				Mesh ? Mesh->GetName() : "nothing", Used ? Used->GetName() : "nothing", (int)*((uint8*)Zipline + InitializedOffset), *bRiding, Hop26::ReadCustomMode(Pawn), SocketOffset[0], SocketOffset[1], SocketOffset[2]);
	}

	inline uint64(__fastcall* PressOriginal)(void* Component, uint64 Kind, void* Third, void* Fourth) = nullptr;

	// The interact key. For an ascender the game gives up before it even asks it, so look at what the player points at ourselves.
	inline uint64 __fastcall PressHook(void* Component, uint64 Kind, void* Third, void* Fourth)
	{
		constexpr int FocusOffset = 0x1C0;
		static const int FocusActorOffset = Fortnite_Version < 26 ? 0x11C : 0x114, FocusPartOffset = FocusActorOffset + 8;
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

	// Getting off early. Space should do that by itself, but doesn't (16:40 on 26 December). So give the game a moment, then call its
	// own function, which also tells the server. It refuses in the first moments of a ride, by a clock that may be off here.
	inline void TickLocal()
	{
		const int StateOffset = GetStateOffset(), BeganOffset = StateOffset + 0x38, CountOffset = StateOffset + 0x1C;
		static ULONGLONG Since = 0, LeaveAt = 0;
		static FLogBudget Budget{ 30 };

		if (!HasLateFixes())
			return;

		auto Pawn = SelfTest::GetLocalPawn();
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		bool* bRiding = Pawn && PawnClass && Pawn->IsA(PawnClass) ? (bool*)Pawn + StateOffset + 0x18 : nullptr;
		auto Time = GetTickCount64();

		if (!bRiding || !*bRiding)
		{
			if (LeaveAt && Budget.Take())
				LOG_INFO(LogInit, "[Zipline] the game let go by itself.");

			static ULONGLONG TellAt = 0;

			if (Since)
				TellAt = Time + 2500;

			if (TellAt && Time >= TellAt && Pawn && PawnClass && Pawn->IsA(PawnClass))
			{
				TellAt = 0;

				if (Budget.Take()) // to compare with the server's (rails26.h)
					LOG_INFO(LogInit, "[Zipline] after the ride, speeds here:{}.", SelfTest::DescribeSpeeds(Pawn));
			}

			Since = LeaveAt = 0;
			return;
		}

		if (!Since)
			Since = Time;

		if (HidingProp26::bLeavePressed && !LeaveAt && Time - Since > 400)
			LeaveAt = Time + 80;

		if (!LeaveAt || Time < LeaveAt)
			return;

		LeaveAt = 0;
		auto End = Pawn->FindFunction("EndZiplining");
		auto Leave = [&] {
			bool Params[0x20]{ true, false }; // by jumping, not by the other way
			Pawn->ProcessEvent(End, Params);
			return !*bRiding;
		};

		if (!End)
		{
			if (Budget.Take())
				LOG_WARN(LogInit, "[Zipline] can't get off: EndZiplining isn't there.");

			return;
		}

		float Began = *(float*)((uint8*)Pawn + BeganOffset);
		int Count = *(int*)((uint8*)Pawn + CountOffset);
		bool bFirst = Leave(), bOff = bFirst;

		if (!bOff)
		{
			*(float*)((uint8*)Pawn + BeganOffset) = 0.f; // long ago
			bOff = Leave();
		}

		if (Budget.Take())
			LOG_INFO(LogInit, "[Zipline] key pressed after {} ms on it: off {} (at once {}), began at {:.1f}, rides {} > {}, custom movement mode {}.", Time - Since, bOff, bFirst, Began, Count,
				*(int*)((uint8*)Pawn + CountOffset), Hop26::ReadCustomMode(Pawn));

		if (bOff)
			Since = 0;
	}

	inline void Install()
	{
		if (!HasLateFixes())
			return;

		// Only the key on 25.30: it finds everything that the first one does.
		auto Address = RvaOnBuild(26.30, 0x7C46044);
		bool bHooked = Address && Hooking::MinHook::Hook((PVOID)Address, (PVOID)BeginInteractHook, (PVOID*)&BeginInteractOriginal, "BeginInteract");
		bool bPress = Hooking::MinHook::Hook((PVOID)(RvaOnBuild(26.30, 0x7E041C8) | RvaOnBuild(25.30, 0x91FC020)), (PVOID)PressHook, (PVOID*)&PressOriginal, "InteractPress");
		LOG_INFO(LogInit, "[Zipline] using ziplines: hooked {}, the key {}.", bHooked, bPress);
	}
}
