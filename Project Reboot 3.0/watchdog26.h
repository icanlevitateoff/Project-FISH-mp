#pragma once

// A frozen server that keeps taking memory can take the whole PC down with it (2026-12-22: the PC ran out of RAM 13 seconds
// after the server froze). Watches from its own thread: logs where the game is stuck, and ends the server if it uses far
// more memory than a match needs.

#include <Windows.h>
#include <Psapi.h>
#include <atomic>
#include <TlHelp32.h>
#include <format>
#include <map>
#include <string>
#include "log.h"

namespace Watchdog26
{
	constexpr SIZE_T MemoryLimit = 14ull << 30; // A full match uses 4 to 5 GB.
	constexpr ULONGLONG StallTime = 8000;

	inline std::atomic<ULONGLONG> LastBeat = 0;
	inline std::atomic<DWORD> GameThread = 0;

	// Called by the server every tick.
	inline void Beat()
	{
		if (!GameThread)
			GameThread = GetCurrentThreadId();

		LastBeat = GetTickCount64();
	}

	inline SIZE_T GetMemory()
	{
		PROCESS_MEMORY_COUNTERS Counters{};
		Counters.cb = sizeof(Counters);
		return K32GetProcessMemoryInfo(GetCurrentProcess(), &Counters, sizeof(Counters)) ? Counters.WorkingSetSize : 0;
	}

	// Whether the bytes before an address are a call, so that it can be a return address. Leftovers and pointers to data mostly aren't.
	inline bool IsAfterCall(ULONG64 Address)
	{
		__try
		{
			auto Code = (const BYTE*)Address;
			return Code[-5] == 0xE8 || Code[-2] == 0xFF && (Code[-1] & 0x38) == 0x10 || Code[-3] == 0xFF && (Code[-2] & 0x38) == 0x10
				|| Code[-6] == 0xFF && (Code[-5] & 0x38) == 0x10 || Code[-7] == 0xFF && (Code[-6] & 0x38) == 0x10;
		}
		__except (1)
		{
			return false;
		}
	}

	inline SIZE_T CopyStack(ULONG64 From, ULONG64* To, int Max)
	{
		__try
		{
			for (int i = 0; i < Max; ++i)
			{
				To[i] = *(ULONG64*)(From + i * 8);
			}

			return Max;
		}
		__except (1)
		{
			return 0;
		}
	}

	// Exe offsets on the stopped thread's stack, newest first: the current instruction (0 if it's outside the exe, as in a wait), then
	// what looks like a return address. Nothing may allocate, log or take a lock while the thread is stopped, since it may hold that lock.
	inline int ReadStack(HANDLE Thread, unsigned* Out, int Max)
	{
		constexpr int Depth = 1500;
		static ULONG64 Values[Depth]; // only the watchdog's own thread comes here
		auto Base = (ULONG64)GetModuleHandleW(0);
		auto Headers = (IMAGE_NT_HEADERS*)(Base + ((IMAGE_DOS_HEADER*)Base)->e_lfanew);
		ULONG64 End = Base + Headers->OptionalHeader.SizeOfImage;
		alignas(16) CONTEXT Context{};
		Context.ContextFlags = CONTEXT_CONTROL;
		SIZE_T Read = 0;
		int Count = 0;

		if (SuspendThread(Thread) == (DWORD)-1)
			return 0;

		bool bKnown = GetThreadContext(Thread, &Context);

		if (bKnown)
		{
			// A stack can end soon after the current place.
			for (int Length = Depth; Length >= 40 && !Read; Length /= 2)
				Read = CopyStack(Context.Rsp, Values, Length);
		}

		ResumeThread(Thread);

		if (!bKnown)
			return 0;

		Out[Count++] = Context.Rip > Base && Context.Rip < End ? (unsigned)(Context.Rip - Base) : 0;

		for (SIZE_T i = 0; i < Read && Count < Max; ++i)
		{
			DWORD64 Image = 0;

			if (Values[i] > Base + 0x1000 && Values[i] < End && RtlLookupFunctionEntry(Values[i], &Image, nullptr) && IsAfterCall(Values[i]))
				Out[Count++] = (unsigned)(Values[i] - Base);
		}

		return Count;
	}

	// What the other threads do. A game thread that waits forever waits for one of them (27.11's lobby froze that way, 30 December).
	inline void LogThreads()
	{
		static auto GetDescription = (HRESULT(WINAPI*)(HANDLE, PWSTR*))GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "GetThreadDescription");
		std::map<std::string, std::pair<int, std::string>> Groups; // by stack: how many threads, and the first names
		auto Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

		if (Snapshot == INVALID_HANDLE_VALUE)
			return;

		THREADENTRY32 Entry{};
		Entry.dwSize = sizeof(Entry);

		for (BOOL bMore = Thread32First(Snapshot, &Entry); bMore; bMore = Thread32Next(Snapshot, &Entry))
		{
			if (Entry.th32OwnerProcessID != GetCurrentProcessId() || Entry.th32ThreadID == GetCurrentThreadId() || Entry.th32ThreadID == GameThread)
				continue;

			auto Thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, Entry.th32ThreadID);

			if (!Thread)
				continue;

			unsigned Stack[16];
			int Count = ReadStack(Thread, Stack, 16);
			std::string Text, Name;

			for (int i = 0; i < Count; ++i)
				Text += std::format(" {:x}", Stack[i]);

			if (PWSTR Description = nullptr; GetDescription && SUCCEEDED(GetDescription(Thread, &Description)) && Description)
			{
				for (auto Letter = Description; *Letter; ++Letter)
					Name += *Letter < 128 ? (char)*Letter : '?';

				LocalFree(Description);
			}

			CloseHandle(Thread);

			if (Count > 1)
			{
				auto& Group = Groups[Text];

				if (++Group.first <= 3)
					Group.second += (Group.second.empty() ? "" : ", ") + (Name.empty() ? std::to_string(Entry.th32ThreadID) : Name);
			}
		}

		CloseHandle(Snapshot);

		for (auto& [Text, Group] : Groups)
			LOG_WARN(LogDev, "Watchdog: {} thread(s) ({}) at{}.", Group.first, Group.second, Text);
	}

	inline void LogStack(const char* Why)
	{
		unsigned Stack[40];
		auto Thread = GameThread ? OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GameThread) : nullptr;
		int Count = Thread ? ReadStack(Thread, Stack, 40) : 0;
		std::string Text;

		for (int i = 0; i < Count; ++i)
			Text += std::format(" {:x}", Stack[i]);

		if (Thread)
			CloseHandle(Thread);

		LOG_WARN(LogDev, "Watchdog: {}. Memory {} MB, the game is at{}.", Why, GetMemory() >> 20, Text.empty() ? " an unknown place" : Text);
	}

	inline DWORD WINAPI Run(LPVOID)
	{
		int StallLogs = 0;
		SIZE_T LastLogged = 0;

		while (true)
		{
			Sleep(200);
			auto Memory = GetMemory();

			MEMORYSTATUSEX System{};
			System.dwLength = sizeof(System);
			bool bPCLow = GlobalMemoryStatusEx(&System) && System.ullAvailPhys < (2ull << 30);

			if (Memory > MemoryLimit || (bPCLow && Memory > (8ull << 30)))
			{
				LogStack("the server uses far too much memory, ending it to protect the PC");
				TerminateProcess(GetCurrentProcess(), 1);
			}

			if (Memory > LastLogged + (1ull << 30))
			{
				LastLogged = Memory;
				LOG_INFO(LogDev, "Watchdog: the server uses {} MB.", Memory >> 20);
			}

			ULONGLONG Beat = LastBeat, Time = GetTickCount64();

			if (!Beat || Time < Beat + StallTime)
				StallLogs = 0;
			else if (StallLogs < 5 && Time >= Beat + StallTime + StallLogs * 1000ull)
			{
				StallLogs++;
				LogStack("the server is stuck");

				if (StallLogs == 1 || StallLogs == 5)
					LogThreads();
			}
		}
	}

	inline void Start()
	{
		if (auto Thread = CreateThread(0, 0, Run, 0, 0, 0))
			CloseHandle(Thread);
	}
}
