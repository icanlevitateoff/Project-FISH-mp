#pragma once

// Client only, 26.30: damage numbers show double. The server sends each hit once with the right damage, and the game adds
// up numbers that arrive close together, so the client must be counting the same hit twice: probably its own predicted hit
// plus the server's. Logs every hit cue with the code that asked for it, and drops the second copy of one.

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "selftest.h"
#include <vector>
#include <cmath>
#include <format>

namespace DamageNumbers26
{
	// AFortPawn::NetMulticast_Athena_BatchedDamageCues_Implementation(const Shared&, NonShared). Offsets from the exe.
	inline void(__fastcall* CueOriginal)(UObject* Pawn, uint8* Shared, uint8* NonShared) = nullptr;

	struct FHit { UObject* Actor; double X, Y, Z; float Magnitude; ULONGLONG Time; };
	inline std::vector<FHit> Hits;

	// The game code that led here, as exe offsets.
	inline std::string Callers()
	{
		void* Frames[14]{};
		int Count = CaptureStackBackTrace(1, 14, Frames, nullptr);
		auto Base = __int64(GetModuleHandleW(0));
		std::string Result;

		for (int i = 0; i < Count; ++i)
		{
			auto Offset = __int64(Frames[i]) - Base;

			if (Offset > 0 && Offset < 0x20000000)
				Result += std::format("{}{:x}", Result.empty() ? "" : " ", Offset);
		}

		return Result;
	}

	inline void __fastcall CueHook(UObject* Pawn, uint8* Shared, uint8* NonShared)
	{
		if (!Pawn || !Shared || !NonShared || Pawn != SelfTest::GetLocalPawn())
			return CueOriginal(Pawn, Shared, NonShared);

		auto Time = GetTickCount64();
		auto Location = (double*)Shared;
		FHit Hit{ *(UObject**)NonShared, Location[0], Location[1], Location[2], *(float*)(Shared + 0x30), Time };
		bool bRepeat = false;

		for (size_t i = 0; i < Hits.size();)
		{
			auto& Old = Hits[i];

			if (Time - Old.Time > 300)
			{
				Hits.erase(Hits.begin() + i);
				continue;
			}

			// Two real shots never land on the same spot; two reports of one shot do.
			if (Hit.Actor && Old.Actor == Hit.Actor && std::abs(Old.Magnitude - Hit.Magnitude) < 0.5f && std::abs(Old.X - Hit.X) < 2 && std::abs(Old.Y - Hit.Y) < 2 && std::abs(Old.Z - Hit.Z) < 2)
			{
				Hits.erase(Hits.begin() + i); // Each report cancels one other.
				bRepeat = true;
				break;
			}

			++i;
		}

		static int Logged = 0;

		if (Logged++ < 60)
		{
			LOG_INFO(LogInit, "[Damage] cue {:.1f} on {} at {:.1f} {:.1f} {:.1f}{}; called from {}.", Hit.Magnitude, Hit.Actor ? Hit.Actor->GetName() : "nothing",
				Hit.X, Hit.Y, Hit.Z, bRepeat ? " is the same hit again, dropped" : "", Callers());
		}

		if (bRepeat)
			return;

		Hits.push_back(Hit);
		CueOriginal(Pawn, Shared, NonShared);
	}

	// The other ways a number can appear, when called by name. Only logged.
	inline void(*AddOriginal)(UObject* Context, void* Stack, void* Ret) = nullptr;
	inline void(*ClientAddOriginal)(UObject* Context, void* Stack, void* Ret) = nullptr;

	inline void LogNumber(const char* Name)
	{
		static int Logged = 0;

		if (Logged++ < 60)
			LOG_INFO(LogInit, "[Damage] {} called from {}.", Name, Callers());
	}

	inline void AddHook(UObject* Context, void* Stack, void* Ret)
	{
		LogNumber("AddDamageNumber");
		AddOriginal(Context, Stack, Ret);
	}

	inline void ClientAddHook(UObject* Context, void* Stack, void* Ret)
	{
		LogNumber("ClientAddDamageNumber");
		ClientAddOriginal(Context, Stack, Ret);
	}

	inline void Install()
	{
		auto CueAddr = RvaOnBuild(26.30, 0x1ADCBE8);

		if (!CueAddr)
			return;

		if (!Hooking::MinHook::Hook((PVOID)CueAddr, (PVOID)CueHook, (PVOID*)&CueOriginal, "DamageCue"))
			LOG_WARN(LogInit, "[Damage] could not hook the damage cue.");

		auto Swap = [](const wchar_t* Path, void* Detour, void** Original) {
			auto Fn = FindObject<UFunction>(Path);

			if (!Fn)
				return;

			*Original = Fn->GetFunc();
			Fn->GetFunc() = Detour;
		};

		Swap(L"/Script/FortniteGame.FortPlayerController.AddDamageNumber", (void*)AddHook, (void**)&AddOriginal);
		Swap(L"/Script/FortniteGame.FortPlayerController.ClientAddDamageNumber", (void*)ClientAddHook, (void**)&ClientAddOriginal);
		LOG_INFO(LogInit, "[Damage] watching damage numbers.");
	}
}
