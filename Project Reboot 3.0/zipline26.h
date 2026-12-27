#pragma once

// 22.30 to 26.30, the player's side: getting on ziplines and ascenders. The prompt shows, but using it goes through the code all buildings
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

	// Where the start of what we know of ZiplineState sits in the pawn, or -1. "bIsZiplining" is 0x18 further on.
	inline int GetStateOffset()
	{
		static int Offset = [] {
			if (HasLateFixes())
				return Fortnite_Version < 26 ? 0x22B0 : 0x2320;

			auto Default = FindObject<UObject>("/Script/FortniteGame.Default__FortPlayerPawn");
			int State = Default ? Default->GetOffset("ZiplineState", false) : -1, Riding = FindOffsetStruct("/Script/FortniteGame.ZiplinePawnState", "bIsZiplining", false);
			LOG_INFO(LogInit, "[Zipline] the pawn's state is at 0x{:x}, whether it rides 0x{:x} further.", State, Riding);
			return State != -1 && Riding != -1 ? State + Riding - 0x18 : -1;
		}();

		return Offset;
	}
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

		if (GetStateOffset() == -1)
			return;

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

	// What the player points at sits in the interaction component behind a pointer, first the actor and right after it the part of it,
	// both weak. On builds where nobody read the two places from the exe, find them the first time that a zipline is there.
	inline int FocusOffset = -1, FocusActorOffset = -1;

	inline bool FindFocus(void* Component, UClass* BaseClass)
	{
		static UClass* PartClass = FindObject<UClass>(L"/Script/Engine.ActorComponent");

		for (int Offset = 0xA0; Offset < 0x300 && PartClass; Offset += 8)
		{
			uint8* Focus = nullptr;
			FWeak Weak[0x200 / 8]{};

			if (!ReadMemory((uint8*)Component + Offset, &Focus, sizeof(Focus)) || (uint64)Focus < 0x10000 || (uint64)Focus % 8)
				continue;

			for (int Shift : { 0, 4 }) // weak pointers only need every fourth byte
			{
				if (!ReadMemory(Focus + Shift, Weak, sizeof(Weak)))
					continue;

				for (int i = 8; i + 1 < 0x200 / 8; ++i)
				{
					auto Object = GetWeak(Weak[i]), Part = GetWeak(Weak[i + 1]);

					if (!Object || !Part || Part->OuterPrivate != Object || !Object->IsA(BaseClass) || !Part->IsA(PartClass))
						continue;

					FocusOffset = Offset;
					FocusActorOffset = i * 8 + Shift;
					LOG_INFO(LogInit, "[Zipline] what the player points at: 0x{:x} > 0x{:x}, found with {}.", FocusOffset, FocusActorOffset, Object->GetName());
					return true;
				}
			}
		}

		return false;
	}

	inline uint64(__fastcall* PressOriginal)(void* Component, uint64 Kind, void* Third, void* Fourth) = nullptr;

	// The interact key. For an ascender the game gives up before it even asks it, so look at what the player points at ourselves.
	inline uint64 __fastcall PressHook(void* Component, uint64 Kind, void* Third, void* Fourth)
	{
		static auto BaseClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaZiplineBase");
		static FLogBudget Budget{ 10 };
		uint8* Focus = nullptr;
		FWeak Actor;
		UObject* Zipline = nullptr;

		if (FocusActorOffset == -1 && HasLateFixes())
		{
			FocusOffset = 0x1C0;
			FocusActorOffset = Fortnite_Version < 26 ? 0x11C : 0x114;
		}

		if (BaseClass && (FocusActorOffset != -1 || FindFocus(Component, BaseClass)) && ReadMemory((uint8*)Component + FocusOffset, &Focus, sizeof(Focus)) && Focus && ReadMemory(Focus + FocusActorOffset, &Actor, sizeof(Actor)))
		{
			auto Object = GetWeak(Actor);
			UsedPart = {};
			ReadMemory(Focus + FocusActorOffset + 8, &UsedPart, sizeof(UsedPart));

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

		if (!HasRides() || StateOffset == -1)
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
		auto Press = RvaOnBuild(26.30, 0x7E041C8) | RvaOnBuild(25.30, 0x91FC020) | RvaOnBuild(24.40, 0x9A441EC) | RvaOnBuild(23.30, 0x865DAA8) | RvaOnBuild(22.40, 0x7A8AE24) | RvaOnBuild(22.30, 0x7D40100);

		if (!Press)
			return;

		// Only the key before 26.30: it finds everything that the first one does.
		auto Address = RvaOnBuild(26.30, 0x7C46044);
		bool bHooked = Address && Hooking::MinHook::Hook((PVOID)Address, (PVOID)BeginInteractHook, (PVOID*)&BeginInteractOriginal, "BeginInteract");
		bool bPress = Hooking::MinHook::Hook((PVOID)Press, (PVOID)PressHook, (PVOID*)&PressOriginal, "InteractPress");
		LOG_INFO(LogInit, "[Zipline] using ziplines: hooked {}, the key {}.", bHooked, bPress);
	}
}
