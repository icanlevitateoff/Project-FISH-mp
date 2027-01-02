#pragma once

// 20.00 and up, server: an ability that the player's game has ended but that still runs here. It refuses to start again and can block others: in
// FISH's match of 2 January (26.30) GAB_SurfaceChange got stuck a second after a car had been left, and harvest, sprint, mantling and meds
// were refused until the match was over, while the player's game said again and again that it had ended it. Two rules against it:
//  - The player's game asks for an ability that already runs here. It never does that while it still runs there, so ours is old. If that goes
//    on for a second, end ours and try again.
//  - The player's game says that it ended an ability, and a second later the very same run still goes on here: end it.
// Log lines start with "Stale ability:"; -nostaleability turns it off.

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include "abilitytrace26.h"
#include "selftest.h"
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace StaleAbility
{
	struct FEnded
	{
		UAbilitySystemComponent* ASC = nullptr;
		int Index = -1, Handle = 0, Key = 0;
		ULONGLONG At = 0;
	};

	struct FRefused
	{
		int Index = -1, Key = 0;
		ULONGLONG Since = 0, Last = 0;
	};

	inline std::vector<FEnded> Ended;

	inline bool IsOff()
	{
		static bool bOff = Fortnite_Version < 20.f || std::string(GetCommandLineA()).find("-nostaleability") != std::string::npos;
		return bOff;
	}

	inline uint8* GetActiveCount(FGameplayAbilitySpec* Spec)
	{
		static int Offset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		return Spec && Offset > 0 ? (uint8*)Spec + Offset : nullptr;
	}

	inline std::vector<UObject*> GetInstances(FGameplayAbilitySpec* Spec)
	{
		static int Offsets[] = { FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "NonReplicatedInstances", false),
			FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ReplicatedInstances", false) };
		std::vector<UObject*> Result;

		for (int Offset : Offsets)
		{
			if (Offset <= 0)
				continue;

			auto& List = *(TArray<UObject*>*)((uint8*)Spec + Offset);

			for (int i = 0; i < List.Num(); ++i)
			{
				if (SelfTest::IsLive(List.at(i)))
					Result.push_back(List.at(i));
			}
		}

		return Result;
	}

	// Which run it is: the key of the request that started it. 0 if that can't be told.
	inline int GetKey(FGameplayAbilitySpec* Spec)
	{
		static int KeyOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilityActivationInfo", "PredictionKeyWhenActivated", false);
		auto Instances = GetInstances(Spec);
		int InfoOffset = Instances.empty() ? -1 : Instances.back()->GetOffset("CurrentActivationInfo", false);
		return InfoOffset <= 0 || KeyOffset == -1 ? 0 : AbilityTrace26::CurrentKey((uint8*)Instances.back() + InfoOffset + KeyOffset);
	}

	inline bool End(UAbilitySystemComponent* ASC, int Handle, const std::string& Why)
	{
		static FLogBudget Budget{ 30 };
		auto Spec = ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Handle });
		auto Count = GetActiveCount(Spec);

		if (!Count || !*Count)
			return false;

		auto Before = AbilityTrace26::DescribeSpec(ASC, FGameplayAbilitySpecHandle{ Handle });

		for (const char* Name : { "K2_EndAbility", "K2_CancelAbility" })
		{
			// Ending one can change the list, so look it up again each time.
			Spec = ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Handle });
			Count = GetActiveCount(Spec);

			if (!Count || !*Count)
				break;

			for (auto Instance : GetInstances(Spec))
				SelfTest::Params(std::string("/Script/GameplayAbilities.GameplayAbility.") + Name).Call(Instance);
		}

		Spec = ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Handle });
		Count = GetActiveCount(Spec);
		bool bByHand = Count && *Count;

		if (bByHand)
			*Count = 0; // nothing of it can be ended any more, only the count is left

		if (Budget.Take())
			LOG_INFO(LogAbilities, "Stale ability: {} {}: {}.", Before, Why, bByHand ? "couldn't be ended, so we only reset its count" : "ended");

		return true;
	}

	// The server refused a player's request. True if what was in the way is gone, and it should be tried once more.
	inline bool OnRefused(UAbilitySystemComponent* ASC, int Handle)
	{
		static std::map<std::pair<UObject*, int>, FRefused> AllRefused; // only compared

		if (IsOff())
			return false;

		auto Spec = ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Handle });
		auto Count = GetActiveCount(Spec);

		if (!Count || !*Count)
			return false;

		auto Time = GetTickCount64();
		int Key = GetKey(Spec);
		auto& Refused = AllRefused[{ ASC, Handle }];

		// Another run, or a long time ago: starts anew.
		if (Refused.Index != ASC->InternalIndex || Refused.Key != Key || Time - Refused.Last > 10000)
			Refused = { ASC->InternalIndex, Key, Time, Time };

		Refused.Last = Time;

		if (Time - Refused.Since < 1000)
			return false;

		auto Since = Time - Refused.Since;
		Refused = {};
		return End(ASC, Handle, std::format("still ran here, and the player has asked for it again for {} ms", Since));
	}

	// The player's game ended an ability. The game's own code comes next.
	inline void OnEnded(UAbilitySystemComponent* ASC, int Handle)
	{
		if (IsOff() || Ended.size() > 200)
			return;

		auto Spec = ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Handle });
		auto Count = GetActiveCount(Spec);
		int Key = Count && *Count ? GetKey(Spec) : 0;

		if (Key)
			Ended.push_back({ ASC, ASC->InternalIndex, Handle, Key, GetTickCount64() });
	}

	// Called for every request of a player's game.
	inline void Watch(UObject* Object, UFunction* Function, void* Parameters)
	{
		static auto EndFn = FindObject<UFunction>(L"/Script/GameplayAbilities.AbilitySystemComponent.ServerEndAbility");

		if (EndFn && Function == EndFn && Object && Parameters)
			OnEnded((UAbilitySystemComponent*)Object, AbilityTrace26::ReadHandle("AbilityToEnd", "ServerEndAbility", Parameters).Handle);
	}

	inline void Check()
	{
		auto Time = GetTickCount64();
		std::vector<FEnded> Due;

		std::erase_if(Ended, [&](const FEnded& Entry) {
			if (Time - Entry.At < 1000)
				return false;

			Due.push_back(Entry);
			return true;
		});

		for (auto& Entry : Due)
		{
			if (GetObjectByIndex(Entry.Index) != Entry.ASC)
				continue;

			auto Spec = Entry.ASC->FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle{ Entry.Handle });
			auto Count = GetActiveCount(Spec);

			if (Count && *Count && GetKey(Spec) == Entry.Key)
				End(Entry.ASC, Entry.Handle, std::format("still ran {} ms after the player's game had ended it", Time - Entry.At));
		}
	}

	inline void Tick(bool (*RunGuarded)(void (*)(void*), void*, void**))
	{
		static ULONGLONG Next = 0;
		static bool bFailed = false;

		if (bFailed || Ended.empty() || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 250;
		void* Address = nullptr;

		if (!RunGuarded([](void*) { Check(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogAbilities, "Stale ability: caught a crash at exe+0x{:x}; off until the server restarts.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
