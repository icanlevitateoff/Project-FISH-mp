#pragma once

// Client only, 26.30: damage numbers show double. Each hit reaches the client once with the right damage, but the player
// controller keeps a queue of numbers to draw and adds a new one to a waiting one for the same victim and attacker. So a
// hit that asks for its number twice (seen in the 23:15 run on 2026-12-22) shows one number of twice the damage. Every
// number passes through one function: log who asks, and keep one number per hit.

#include "reboot.h"
#include "finder.h"
#include "hooking.h"
#include "selftest.h"
#include <algorithm>
#include <vector>
#include <unordered_map>
#include <cmath>
#include <format>

namespace DamageNumbers26
{
	struct FCallers
	{
		std::string Text; // exe offsets
		uint64 Hash = 0;
	};

	inline FCallers GetCallers()
	{
		void* Frames[16]{};
		int Count = CaptureStackBackTrace(1, 16, Frames, nullptr);
		auto Base = __int64(GetModuleHandleW(0));
		FCallers Result;

		for (int i = 0; i < Count; ++i)
		{
			auto Offset = __int64(Frames[i]) - Base;

			if (Offset > 0 && Offset < 0x20000000)
			{
				Result.Text += std::format("{}{:x}", Result.Text.empty() ? "" : " ", Offset);
				Result.Hash = Result.Hash * 1099511628211ull + (uint64)Offset;
			}
		}

		return Result;
	}

	// AFortPawn::NetMulticast_Athena_BatchedDamageCues_Implementation(const Shared&, NonShared): one hit from the server.
	inline void(__fastcall* CueOriginal)(UObject* Pawn, uint8* Shared, uint8* NonShared) = nullptr;
	inline int CueSerial = 0;
	inline int CurrentCue = 0; // 0 outside a cue
	inline float CurrentMagnitude = 0.f;

	inline void __fastcall CueHook(UObject* Pawn, uint8* Shared, uint8* NonShared)
	{
		int PreviousCue = CurrentCue;
		float PreviousMagnitude = CurrentMagnitude;
		CurrentCue = ++CueSerial;
		CurrentMagnitude = Shared ? *(float*)(Shared + 0x30) : 0.f;
		CueOriginal(Pawn, Shared, NonShared);
		CurrentCue = PreviousCue;
		CurrentMagnitude = PreviousMagnitude;
	}

	// AFortPlayerControllerAthena::AddDamageNumber_Implementation. It does more than the function it overrides (0x1917600):
	// that one put nothing in its queue in the 23:15 run, yet the number showed.
	using AddNumberFn = void(__fastcall*)(UObject* PlayerController, float Damage, UObject* DamagedActor, UObject* DamageCauser, void* EffectContext,
		void* DamageTags, bool bIsCriticalDamage, void* OverridePosition, void* HitNormal, bool bShowZeroDamage);
	inline AddNumberFn AddNumberOriginal = nullptr;

	struct FNumber
	{
		UObject* Actor;
		float Damage;
		int Cue;
		uint64 Callers;
		ULONGLONG Time;
		bool bPaired = false; // its second half has been dropped
	};

	inline std::vector<FNumber> Numbers;

	inline void __fastcall AddNumberHook(UObject* PlayerController, float Damage, UObject* DamagedActor, UObject* DamageCauser, void* EffectContext,
		void* DamageTags, bool bIsCriticalDamage, void* OverridePosition, void* HitNormal, bool bShowZeroDamage)
	{
		auto Time = GetTickCount64();
		auto Callers = GetCallers();
		bool bRepeat = false;
		float Asked = Damage;

		// The server's damage is the real one.
		if (CurrentCue && CurrentMagnitude > 0.f && std::abs(Damage - CurrentMagnitude * 2.f) < 0.5f)
			Damage = CurrentMagnitude;

		for (size_t i = 0; i < Numbers.size();)
		{
			if (Time - Numbers[i].Time > 150)
			{
				Numbers.erase(Numbers.begin() + i);
				continue;
			}

			auto& Old = Numbers[i++];

			if (!DamagedActor || Old.Actor != DamagedActor || std::abs(Old.Damage - Damage) > 0.5f)
				continue;

			// The game asks for each hit's number twice, once inside our cue hook and once outside it, because its list of
			// player controllers holds ours twice. Pair the two up, so a quick second shot still gets its own number.
			bool bSameCue = CurrentCue && Old.Cue == CurrentCue;
			bool bOtherHalf = !CurrentCue != !Old.Cue && !Old.bPaired;
			bool bSameMoment = !CurrentCue && !Old.Cue && Old.Callers == Callers.Hash && Time - Old.Time <= 2;

			if (bSameCue || bOtherHalf || bSameMoment)
			{
				Old.bPaired = Old.bPaired || bOtherHalf;
				bRepeat = true;
				break;
			}
		}

		// 26.30: QueuedDamageNumbers, 0xA8 bytes per entry with the number at +0x34.
		auto Queue = (uint8*)PlayerController + 0x1A10;
		int Before = *(int*)(Queue + 8);

		if (!bRepeat)
		{
			Numbers.push_back({ DamagedActor, Damage, CurrentCue, Callers.Hash, Time });
			AddNumberOriginal(PlayerController, Damage, DamagedActor, DamageCauser, EffectContext, DamageTags, bIsCriticalDamage, OverridePosition, HitNormal, bShowZeroDamage);
		}

		static int Logged = 0;

		if (Logged++ < 80)
		{
			int After = *(int*)(Queue + 8);
			auto Entries = *(uint8**)Queue;
			int Last = After > 0 && Entries ? *(int*)(Entries + (After - 1) * 0xA8 + 0x34) : -1;

			LOG_INFO(LogInit, "[Damage] number {:.1f} on {} by {}, cue {} ({:.1f}){}: queue {} -> {}, last number {}, native numbers {}, numbers actor {}, called from {}.", Asked,
				DamagedActor ? DamagedActor->GetName() : "nothing", DamageCauser ? DamageCauser->GetName() : "nothing", CurrentCue, CurrentMagnitude,
				bRepeat ? ", the same hit again, dropped" : Asked != Damage ? ", halved" : "", Before, After, Last,
				*((uint8*)PlayerController + 0x1441) ? "off" : "on", *(void**)((uint8*)PlayerController + 0x1A20) ? "there" : "missing", Callers.Text);
		}
	}

	// What FISH sees isn't drawn from the queue above but by a widget (FortUserWidget_DamageNumbers). It hears of each hit from the
	// pawn's DisplayHitNotify, which goes off twice per hit, and adds up what it hears: a hit of 20 showed 40, the next made it 80.
	// This is the widget's function that adds one hit. Drop the second of a pair.
	using WidgetAddFn = void(__fastcall*)(UObject* Widget, double Damage, bool A, bool B, uint8 Type, UObject* HitActor, FVector* Location, void* Tags);
	inline WidgetAddFn WidgetAddOriginal = nullptr;

	struct FShown { UObject* Widget; UObject* Actor; double Damage; ULONGLONG Time; int Cue; };
	inline std::vector<FShown> Shown;

	inline void __fastcall WidgetAddHook(UObject* Widget, double Damage, bool A, bool B, uint8 Type, UObject* HitActor, FVector* Location, void* Tags)
	{
		constexpr ULONGLONG PairTime = 50; // Two hits of the fastest guns are further apart than this.
		auto Time = GetTickCount64();
		ULONGLONG Gap = 0;
		bool bRepeat = false;

		for (size_t i = 0; i < Shown.size();)
		{
			if (Time - Shown[i].Time > PairTime)
			{
				Shown.erase(Shown.begin() + i);
				continue;
			}

			if (!bRepeat && Shown[i].Widget == Widget && Shown[i].Actor == HitActor && std::abs(Shown[i].Damage - Damage) < 0.01)
			{
				bRepeat = true;
				Gap = Time - Shown[i].Time;
				Shown.erase(Shown.begin() + i); // paired up: a third one is a new hit
				continue;
			}

			++i;
		}

		static int Logged = 0;

		if (Logged++ < 80)
		{
			LOG_INFO(LogInit, "[Damage] the widget {} gets {:.1f} on {}, cue {}{}, called from {}.", Widget ? Widget->GetName() : "none", Damage, HitActor ? HitActor->GetName() : "nothing", CurrentCue,
				bRepeat ? std::format(", the same hit again after {} ms, dropped", Gap) : "", GetCallers().Text);
		}

		if (bRepeat)
			return;

		Shown.push_back({ Widget, HitActor, Damage, Time, CurrentCue });
		WidgetAddOriginal(Widget, Damage, A, B, Type, HitActor, Location, Tags);
	}

	// UEngine::GetAllLocalPlayerControllers. Every local hit effect loops over this list, and it holds our one player
	// controller twice, so whatever is done per entry is done twice. Keep each controller once.
	inline void(__fastcall* GetLocalControllersOriginal)(UObject* Engine, TArray<UObject*>* List) = nullptr;

	inline void __fastcall GetLocalControllersHook(UObject* Engine, TArray<UObject*>* List)
	{
		GetLocalControllersOriginal(Engine, List);

		if (!List || !List->Data || List->ArrayNum < 2 || List->ArrayNum > 64)
			return;

		int Before = List->ArrayNum;
		int Kept = 0;

		for (int i = 0; i < Before; ++i)
		{
			bool bSeen = false;

			for (int k = 0; k < Kept && !bSeen; ++k)
				bSeen = List->Data[k] == List->Data[i];

			if (!bSeen)
				List->Data[Kept++] = List->Data[i];
		}

		List->ArrayNum = Kept;
		static int Logged = 0;

		if (Logged++ < 5)
			LOG_INFO(LogInit, "[Damage] the list of local player controllers had {} entries, {} different ones.", Before, Kept);
	}

	// Lets the game state's components change a number before it is queued: (game state, number info with the damage at
	// +0x34, victim, causer, hit position). Only reached when the game's own numbers are on.
	inline uint64(__fastcall* ModifyOriginal)(UObject* GameState, uint8* Info, uint64 Victim, uint64 Causer, uint64 HitPosition, uint64 Unused) = nullptr;

	inline uint64 __fastcall ModifyHook(UObject* GameState, uint8* Info, uint64 Victim, uint64 Causer, uint64 HitPosition, uint64 Unused)
	{
		int Before = Info ? *(int*)(Info + 0x34) : 0;
		auto Result = ModifyOriginal(GameState, Info, Victim, Causer, HitPosition, Unused);
		static int Logged = 0;

		if (Info && Logged++ < 40)
			LOG_INFO(LogInit, "[Damage] the game draws {}, after its modifiers {}.", Before, *(int*)(Info + 0x34));

		return Result;
	}

	// 25.30: the function above is built into its caller there, OnDamageDealt of the same widget. That one is called as an event, so
	// drop the second of a pair here. True when this one shouldn't run.
	inline bool IsRepeat(UObject* Widget, UFunction* Function, const void* Params)
	{
		struct FLast { UObject* Actor = nullptr; double Damage = 0.0; ULONGLONG Time = 0; };
		static bool bOurs = std::abs(Fortnite_Version - 25.30) < 0.001;
		static std::unordered_map<void*, bool> Known;
		static std::vector<FLast> Seen;

		if (!bOurs || !Widget || !Function || !Params)
			return false;

		auto Found = Known.find(Function);

		if (Found == Known.end())
		{
			auto Name = Function->GetPathName();
			Found = Known.emplace(Function, Name.ends_with("OnDamageDealt") && Name.find("DamageNumbers") != std::string::npos).first;

			if (Found->second)
				LOG_INFO(LogInit, "[Damage] watching {} ({} bytes).", Name, Function->GetPropertiesSize());
		}

		if (!Found->second || Function->GetPropertiesSize() < 0x50)
			return false;

		double Damage = *(double*)Params;
		auto Actor = *(UObject**)((uint8*)Params + 0x10);
		auto Time = GetTickCount64();
		std::erase_if(Seen, [&](const FLast& Last) { return Time - Last.Time > 50; }); // the fastest guns are slower than this
		auto Pair = std::find_if(Seen.begin(), Seen.end(), [&](const FLast& Last) { return Last.Actor == Actor && std::abs(Last.Damage - Damage) < 0.01; });
		bool bRepeat = Pair != Seen.end();
		static FLogBudget Budget{ 30 };

		if (Budget.Take())
			LOG_INFO(LogInit, "[Damage] the widget hears of {:.1f} on {}{}.", Damage, Actor ? Actor->GetName() : "nothing", bRepeat ? ", the same hit again, dropped" : "");

		if (bRepeat)
			Seen.erase(Pair); // a third one is a new hit
		else
			Seen.push_back({ Actor, Damage, Time });

		return bRepeat;
	}

	// 22.30 to 23.30: no such widget, so drop the second of a pair at the controller's own function. It's virtual, and its place in the
	// table isn't the same everywhere: read it from the script version of the function, which calls it ("call [rax+...]").
	inline AddNumberFn LateOriginal = nullptr;

	inline void __fastcall LateHook(UObject* PlayerController, float Damage, UObject* DamagedActor, UObject* DamageCauser, void* EffectContext,
		void* DamageTags, bool bIsCriticalDamage, void* OverridePosition, void* HitNormal, bool bShowZeroDamage)
	{
		struct FLast { UObject* Actor; float Damage; ULONGLONG Time; };
		static std::vector<FLast> Seen;
		auto Time = GetTickCount64();
		std::erase_if(Seen, [&](const FLast& Last) { return Time - Last.Time > 50; }); // the fastest guns are slower than this
		auto Pair = std::find_if(Seen.begin(), Seen.end(), [&](const FLast& Last) { return Last.Actor == DamagedActor && std::abs(Last.Damage - Damage) < 0.01f; });
		bool bRepeat = Pair != Seen.end();
		static FLogBudget Budget{ 30 };

		if (Budget.Take())
		{
			LOG_INFO(LogInit, "[Damage] number {:.1f} on {} by {}{}, called from {}.", Damage, DamagedActor ? DamagedActor->GetName() : "nothing", DamageCauser ? DamageCauser->GetName() : "nothing",
				bRepeat ? ", the same hit again, dropped" : "", GetCallers().Text);
		}

		if (bRepeat)
		{
			Seen.erase(Pair); // a third one is a new hit
			return;
		}

		Seen.push_back({ DamagedActor, Damage, Time });
		LateOriginal(PlayerController, Damage, DamagedActor, DamageCauser, EffectContext, DamageTags, bIsCriticalDamage, OverridePosition, HitNormal, bShowZeroDamage);
	}

	// Called now and then, until there is a controller of a match to read it from.
	inline void InstallLate()
	{
		static bool bDone = Fortnite_Version < 22.299 || Fortnite_Version > 23.301;

		if (bDone)
			return;

		static auto ControllerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerControllerAthena");
		auto Controller = SelfTest::GetLocalPC();

		if (!ControllerClass || !Controller || !Controller->IsA(ControllerClass))
			return;

		bDone = true;
		UFunction* Function = nullptr;

		for (auto Path : { L"/Script/FortniteGame.FortPlayerController.AddDamageNumber", L"/Script/FortniteGame.FortPlayerControllerAthena.AddDamageNumber", L"/Script/FortniteGame.FortPlayerControllerZone.AddDamageNumber" })
		{
			if (!Function)
				Function = FindObject<UFunction>(Path);
		}

		auto Exec = Function && Offsets::Func ? (uint8*)Function->GetFunc() : nullptr;
		int Slot = 0;

		for (int i = 0; Exec && !Slot && i < 0x340; ++i)
		{
			int Offset = *(int*)(Exec + i + 2);

			if (Exec[i] == 0xFF && Exec[i + 1] == 0x90 && Offset >= 0x1000 && Offset < 0x3000 && Offset % 8 == 0)
				Slot = Offset;
		}

		auto Base = __int64(GetModuleHandleW(0));
		auto Target = Slot ? __int64(Controller->VFTable[Slot / 8]) : 0;

		if (Target <= Base || Target - Base > 0x20000000)
		{
			LOG_WARN(LogInit, "[Damage] can't find the controller's number function (script function {}, slot 0x{:x}), so numbers may show double.", Function ? "found" : "missing", Slot);
			return;
		}

		bool bHooked = Hooking::MinHook::Hook((PVOID)Target, (PVOID)LateHook, (PVOID*)&LateOriginal, "AddDamageNumber");
		LOG_INFO(LogInit, "[Damage] the controller's number function: slot 0x{:x}, exe+0x{:x}, {}.", Slot, Target - Base, bHooked ? "hooked" : "NOT hooked");
	}

	// Every script event about damage numbers: shows which part of the game draws them. Called for each ProcessEvent.
	inline void WatchEvents(UObject* Object, UFunction* Function)
	{
		static DWORD Thread = GetCurrentThreadId();
		static std::unordered_map<void*, bool> IsAboutNumbers;
		static int Logged = 0;

		if (!Object || !Function || Logged >= 60 || GetCurrentThreadId() != Thread || std::abs(Fortnite_Version - 26.30) > 0.001)
			return;

		auto Found = IsAboutNumbers.find(Function);

		if (Found == IsAboutNumbers.end())
			Found = IsAboutNumbers.emplace(Function, Function->GetName().find("DamageNumber") != std::string::npos).first;

		if (!Found->second)
			return;

		++Logged;
		LOG_INFO(LogInit, "[Damage] event {} on {}.", Function->GetName(), Object->GetName());
	}

	inline void Install()
	{
		auto CueAddr = RvaOnBuild(26.30, 0x1ADCBE8);
		auto AddNumberAddr = RvaOnBuild(26.30, 0x797FA54);

		if (!CueAddr || !AddNumberAddr)
		{
			// The other builds: only what we need for a right number. The list below holds our controller once per world the client
			// has, so every hit was counted twice.
			auto ListAddr = RvaOnBuild(22.30, 0xF4FB08) | RvaOnBuild(22.40, 0x101AB24) | RvaOnBuild(23.30, 0xFE44F0) | RvaOnBuild(24.40, 0x116B608) | RvaOnBuild(25.30, 0x1275078) | RvaOnBuild(27.11, 0x1624368) | RvaOnBuild(28.00, 0x125858C) | RvaOnBuild(30.00, 0x1885308);
			auto WidgetAddr = RvaOnBuild(24.40, 0xB3F85A4) | RvaOnBuild(27.11, 0xB37D430) | RvaOnBuild(28.00, 0xAABA750) | RvaOnBuild(30.00, 0xB8BDA00); // 25.30 has it built into its caller, 22.30 to 23.30 have none

			if (ListAddr)
				Hooking::MinHook::Hook((PVOID)ListAddr, (PVOID)GetLocalControllersHook, (PVOID*)&GetLocalControllersOriginal, "GetAllLocalPlayerControllers");

			if (WidgetAddr)
				Hooking::MinHook::Hook((PVOID)WidgetAddr, (PVOID)WidgetAddHook, (PVOID*)&WidgetAddOriginal, "DamageNumbersWidget");

			if (ListAddr || WidgetAddr)
			{
				LOG_INFO(LogInit, "[Damage] this build: the list of controllers {}, the widget {}.", ListAddr ? "hooked" : "not known", WidgetAddr ? "hooked" : "not known");
			}

			return;
		}

		bool bCue = Hooking::MinHook::Hook((PVOID)CueAddr, (PVOID)CueHook, (PVOID*)&CueOriginal, "DamageCue");
		bool bNumber = Hooking::MinHook::Hook((PVOID)AddNumberAddr, (PVOID)AddNumberHook, (PVOID*)&AddNumberOriginal, "AddDamageNumber");
		bool bList = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x1243BB8), (PVOID)GetLocalControllersHook, (PVOID*)&GetLocalControllersOriginal, "GetAllLocalPlayerControllers");
		bool bWidget = Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x9CB1214), (PVOID)WidgetAddHook, (PVOID*)&WidgetAddOriginal, "DamageNumbersWidget");
		Hooking::MinHook::Hook((PVOID)RvaOnBuild(26.30, 0x7931CA4), (PVOID)ModifyHook, (PVOID*)&ModifyOriginal, "ModifyDamageNumberInfo");
		LOG_INFO(LogInit, "[Damage] watching damage numbers (cue {}, number {}, controllers {}, widget {}).", bCue, bNumber, bList, bWidget);
	}
}
