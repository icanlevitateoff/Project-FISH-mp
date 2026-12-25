#pragma once

// 26.x: Verse, the scripting language of UEFN. Named characters use it, and a few other things in normal matches. Scripts run in a
// "Mind", an object of the Verse class /Verse.org/Concurrency/mind that the world's VerseWorldSubsystem holds on to. The code that
// makes it isn't in the game we run as a server, so nothing written in Verse ever started: most of it checks for the Mind and does
// nothing, and the behaviour of a character (ai_behavior) crashed the server. So make the Mind here, before anybody joins.
// Off with -noverse; also off for one run after a server that stopped soon after starting its first script.

#include "reboot.h"
#include "fishbots.h"
#include "finder.h"
#include "GameplayStatics.h"
#include "hooking.h"
#include "livingworld26.h"
#include "UObjectArray.h"
#include <cstring>
#include <string>

namespace Verse26
{
	constexpr int SubsystemMindOffset = 0x30, MindStateOffset = 0x48, MindSize = 0x50;
	constexpr int Running = 1; // 0 is new, 2 is shut down

	inline UObject* Subsystem = nullptr;
	inline UObject* Mind = nullptr;
	inline int MindIndex = -1;
	inline ULONGLONG FirstScript = 0; // when the first behaviour started
	inline bool bOff = false;

	// A file from before the first script until a minute later. If it's there at a start, the last server didn't get that far.
	inline std::wstring GetGuardPath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		return Folder + L"\\verse-starting.txt";
	}

	inline int GetState()
	{
		return Mind && GetObjectByIndex(MindIndex) == Mind ? *(int*)((uint8*)Mind + MindStateOffset) : -1;
	}

	inline bool IsRunning()
	{
		return !bOff && Subsystem && *(UObject**)((uint8*)Subsystem + SubsystemMindOffset) == Mind && GetState() == Running;
	}

	inline UClass* FindMindClass()
	{
		// The game keeps a weak pointer to it.
		if (auto Weak = (int*)RvaOnBuild(26.30, 0xE9FBCF8))
		{
			auto Item = Weak[0] > 0 && Weak[1] ? GetItemByIndex(Weak[0]) : nullptr;

			if (Item && Item->SerialNumber == Weak[1] && Item->Object)
				return (UClass*)Item->Object;
		}

		for (auto Path : { "/Verse.org/Concurrency.mind", "/Verse.org/Concurrency/mind.mind", "/Verse.org/Concurrency.Concurrency_mind" })
		{
			if (auto Found = FindObject<UClass>(std::string(Path)))
				return Found;
		}

		return nullptr;
	}

	inline UObject* FindSubsystem()
	{
		static auto SubsystemClass = FindObject<UClass>(L"/Script/VerseEngine.VerseWorldSubsystem");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__SubsystemBlueprintLibrary");
		static FishBots::FnCall Get("/Script/Engine.SubsystemBlueprintLibrary.GetWorldSubsystem");

		if (!SubsystemClass || !Library || !Get.IsValid())
			return nullptr;

		Get.Reset().Set<UObject*>("ContextObject", GetWorld()).Set<UObject*>("Class", SubsystemClass).Call(Library);
		return Get.Get<UObject*>("ReturnValue", nullptr);
	}

	// Returns what went wrong, or an empty text.
	inline std::string Start()
	{
		Subsystem = FindSubsystem();

		if (!Subsystem)
			return "the world has no Verse subsystem";

		auto& Slot = *(UObject**)((uint8*)Subsystem + SubsystemMindOffset);

		if (!Slot)
		{
			auto Class = FindMindClass();

			if (!Class)
				return "the class of the Mind isn't there";

			if (((UStruct*)Class)->GetPropertiesSize() != MindSize)
				return std::format("the class of the Mind is {} with {} bytes", ((UObject*)Class)->GetPathName(), ((UStruct*)Class)->GetPropertiesSize());

			auto Made = UGameplayStatics::SpawnObject(Class, Subsystem);

			if (!Made)
				return "the game didn't make a Mind";

			Slot = Made; // the subsystem keeps it from being cleaned up
		}

		Mind = Slot;
		MindIndex = Mind->InternalIndex;
		auto& State = *(int*)((uint8*)Mind + MindStateOffset);
		LOG_INFO(LogDev, "Verse: the Mind is {}, state {}, now running.", Mind->GetFullName(), State);
		State = Running;
		return "";
	}

	// The behaviour of a character starts. Without a running Mind the game writes to a script that isn't there.
	inline void(__fastcall* BehaviorBeginPlayOriginal)(UObject* Behavior) = nullptr;

	inline void __fastcall BehaviorBeginPlayHook(UObject* Behavior)
	{
		static FLogBudget Budget{ 40 };
		bool bLog = Budget.Take();

		// The game calls OnBegin without checking that the script has one.
		bool bRunning = IsRunning();
		bool bHasScript = bRunning && Behavior->FindFunction("OnBegin");

		if (!bHasScript)
		{
			((void(__fastcall*)(UObject*))RvaOnBuild(26.30, 0x982F920))(Behavior); // finds its owner; the game stops here too for one without Verse

			if (bLog)
				LOG_INFO(LogDev, "Verse: {}, so {} doesn't start.", bRunning ? "there is no OnBegin" : "isn't running", Behavior->GetFullName());

			return;
		}

		if (!FirstScript)
		{
			FirstScript = GetTickCount64();
			auto File = CreateFileW(GetGuardPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

			if (File != INVALID_HANDLE_VALUE)
				CloseHandle(File);
		}

		if (bLog)
			LOG_INFO(LogDev, "Verse: starting {}.", Behavior->GetFullName());

		BehaviorBeginPlayOriginal(Behavior);

		if (bLog)
			LOG_INFO(LogDev, "Verse: started, the Mind has {} scripts and state {}.", *(int*)((uint8*)Mind + 0x40), GetState());
	}

	// Without this no character may be made.
	inline bool InstallGuard()
	{
		static int Result = -1;

		if (Result == -1)
		{
			auto Addr = RvaOnBuild(26.30, 0x982F9B0);
			static const uint8 Expected[] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x55, 0x57, 0x41, 0x56 };
			Result = Addr && !memcmp((void*)Addr, Expected, sizeof(Expected))
				&& Hooking::MinHook::Hook((PVOID)Addr, (PVOID)BehaviorBeginPlayHook, (PVOID*)&BehaviorBeginPlayOriginal, "VerseBehaviorBeginPlay");
		}

		return Result == 1;
	}

	inline void Tick()
	{
		static ULONGLONG Next = 0;
		static bool bTried = false;
		static int Restarts = 0;

		if (!RvaOnBuild(26.30, 1) || GetTickCount64() < Next || !LivingWorld26::bStarted)
			return;

		Next = GetTickCount64() + 1000;

		if (!bTried)
		{
			bTried = true;
			bool bGuard = GetFileAttributesW(GetGuardPath().c_str()) != INVALID_FILE_ATTRIBUTES;
			bOff = std::string(GetCommandLineA()).find("-noverse") != std::string::npos || bGuard;

			if (bGuard)
			{
				DeleteFileW(GetGuardPath().c_str());
				LOG_WARN(LogDev, "Verse: the last server stopped soon after its first script, so this one runs without Verse. The next one tries again.");
			}

			if (!InstallGuard() || bOff)
				return;

			void* Address = nullptr;
			static std::string Problem;

			if (!FishBots::RunGuarded([](void*) { Problem = Start(); }, nullptr, &Address))
			{
				bOff = true;
				LOG_ERROR(LogDev, "Verse: caught a crash at exe+0x{:x} while starting.", __int64(Address) - __int64(GetModuleHandleW(0)));
			}
			else if (!Problem.empty())
			{
				bOff = true;
				LOG_WARN(LogDev, "Verse: can't start, {}.", Problem);
			}

			return;
		}

		if (bOff)
			return;

		if (FirstScript && GetTickCount64() - FirstScript > 60000)
		{
			static bool bCleared = false;

			if (!bCleared)
			{
				bCleared = true;
				DeleteFileW(GetGuardPath().c_str());
				LOG_INFO(LogDev, "Verse: a minute after the first script, the Mind has {} scripts and state {}.", GetState() == -1 ? -1 : *(int*)((uint8*)Mind + 0x40), GetState());
			}
		}

		// Scripts can shut it down.
		if (int State = GetState(); State != Running && Restarts < 3)
		{
			++Restarts;
			LOG_WARN(LogDev, "Verse: the Mind stopped (state {}), making a new one.", State);
			*(UObject**)((uint8*)Subsystem + SubsystemMindOffset) = nullptr;

			if (auto Problem = Start(); !Problem.empty())
			{
				bOff = true;
				LOG_WARN(LogDev, "Verse: can't start again, {}.", Problem);
			}
		}
	}
}
