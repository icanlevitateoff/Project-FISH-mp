#pragma once

// A frozen server that keeps taking memory can take the whole PC down with it (2026-12-22: the PC ran out of RAM 13 seconds
// after the server froze). Watches from its own thread: logs where the game is stuck, and ends the server if it uses far
// more memory than a match needs.

#include <Windows.h>
#include <Psapi.h>
#include <atomic>
#include <format>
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

	// Exe offsets on the stopped thread's stack, newest first: the current instruction, then everything that looks like a
	// return address. Nothing may allocate or log while the thread is stopped, since it may hold that lock.
	inline int ReadStack(HANDLE Thread, unsigned* Out, int Max)
	{
		auto Base = (ULONG64)GetModuleHandleW(0);
		auto Headers = (IMAGE_NT_HEADERS*)(Base + ((IMAGE_DOS_HEADER*)Base)->e_lfanew);
		ULONG64 CodeStart = Base + Headers->OptionalHeader.BaseOfCode, CodeEnd = CodeStart + Headers->OptionalHeader.SizeOfCode;
		alignas(16) CONTEXT Context{};
		Context.ContextFlags = CONTEXT_CONTROL;
		int Count = 0;

		if (SuspendThread(Thread) == (DWORD)-1)
			return 0;

		if (GetThreadContext(Thread, &Context))
		{
			Out[Count++] = (unsigned)(Context.Rip - Base);

			__try
			{
				for (int i = 0; i < 1500 && Count < Max; ++i)
				{
					auto Value = *(ULONG64*)(Context.Rsp + i * 8);

					if (Value > CodeStart && Value < CodeEnd)
						Out[Count++] = (unsigned)(Value - Base);
				}
			}
			__except (1)
			{
			}
		}

		ResumeThread(Thread);
		return Count;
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
			}
		}
	}

	inline void Start()
	{
		if (auto Thread = CreateThread(0, 0, Run, 0, 0, 0))
			CloseHandle(Thread);
	}
}
