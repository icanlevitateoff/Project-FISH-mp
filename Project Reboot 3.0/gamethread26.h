#pragma once

// Our start-up runs on its own thread and looks up hundreds of objects. If the game happens to clean up its memory at that
// moment, it stops with "Illegal call to StaticFindObjectFast() while serializing object data or garbage collecting!" (23.30,
// 27 December, 2 seconds after the DLL was loaded). So let the game's main thread wait while we look things up. It waits where it
// fetches its Windows messages, once per frame: it's never busy with memory or loading there.

#include <Windows.h>
#include <TlHelp32.h>
#include <atomic>
#include "log.h"

namespace GameThread26
{
	constexpr DWORD MaxStart = 10000; // How long we wait for the game to reach that place.
	constexpr DWORD MaxPause = 20000; // The game goes on after this, whatever we do.

	inline std::atomic<DWORD> ThreadId = 0;
	inline std::atomic<bool> bWanted = false;
	inline HANDLE Paused = nullptr;
	inline HANDLE Resume = nullptr;

	// Windows calls this on the game's main thread.
	inline LRESULT CALLBACK MessageHook(int Code, WPARAM WParam, LPARAM LParam)
	{
		if (Code >= 0 && GetCurrentThreadId() == ThreadId && bWanted.exchange(false))
		{
			SetEvent(Paused);
			WaitForSingleObject(Resume, MaxPause);
		}

		return CallNextHookEx(nullptr, Code, WParam, LParam);
	}

	// The thread the process started with.
	inline DWORD FindMainThread()
	{
		auto Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

		if (Snapshot == INVALID_HANDLE_VALUE)
			return 0;

		DWORD Result = 0;
		ULONGLONG Oldest = ~0ull;
		THREADENTRY32 Entry{};
		Entry.dwSize = sizeof(Entry);

		for (BOOL bMore = Thread32First(Snapshot, &Entry); bMore; bMore = Thread32Next(Snapshot, &Entry))
		{
			if (Entry.th32OwnerProcessID != GetCurrentProcessId())
				continue;

			auto Thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, Entry.th32ThreadID);

			if (!Thread)
				continue;

			FILETIME Created{}, Exited{}, Kernel{}, User{};

			if (GetThreadTimes(Thread, &Created, &Exited, &Kernel, &User))
			{
				ULONGLONG Time = ((ULONGLONG)Created.dwHighDateTime << 32) | Created.dwLowDateTime;

				if (Time < Oldest)
				{
					Oldest = Time;
					Result = Entry.th32ThreadID;
				}
			}

			CloseHandle(Thread);
		}

		CloseHandle(Snapshot);
		return Result;
	}

	// The game waits from here until End, or until this goes out of scope.
	class FPause
	{
	public:
		explicit FPause(const char* InWhat) : What(InWhat)
		{
			if (!ThreadId)
				ThreadId = FindMainThread();

			if (!Paused)
				Paused = CreateEventW(nullptr, FALSE, FALSE, nullptr);

			if (!Resume)
				Resume = CreateEventW(nullptr, FALSE, FALSE, nullptr);

			auto Hook = ThreadId && Paused && Resume ? SetWindowsHookExW(WH_GETMESSAGE, MessageHook, nullptr, ThreadId) : nullptr;

			if (!Hook)
			{
				LOG_WARN(LogInit, "The game doesn't wait for \"{}\": no hook (thread {}, error {}).", What, ThreadId.load(), GetLastError());
				return;
			}

			ResetEvent(Paused);
			ResetEvent(Resume);
			bWanted = true;
			Start = GetTickCount64();

			while (!bPaused && GetTickCount64() < Start + MaxStart)
			{
				PostThreadMessageW(ThreadId, WM_NULL, 0, 0); // so that there is a message to fetch
				bPaused = WaitForSingleObject(Paused, 100) == WAIT_OBJECT_0;
			}

			// Too late, unless the game got there in this very moment.
			if (!bPaused && !bWanted.exchange(false))
				bPaused = WaitForSingleObject(Paused, 1000) == WAIT_OBJECT_0;

			UnhookWindowsHookEx(Hook);

			if (bPaused)
			{
				LOG_INFO(LogInit, "The game waits for \"{}\" (after {} ms).", What, GetTickCount64() - Start);
			}
			else
			{
				LOG_WARN(LogInit, "The game doesn't wait for \"{}\": it didn't fetch a message in time.", What);
			}

			Start = GetTickCount64();
		}

		void End()
		{
			if (!bPaused)
				return;

			bPaused = false;
			auto Took = GetTickCount64() - Start;
			SetEvent(Resume);

			if (Took < MaxPause)
			{
				LOG_INFO(LogInit, "\"{}\" took {} ms, the game goes on.", What, Took);
			}
			else
			{
				LOG_WARN(LogInit, "\"{}\" took {} ms, the game went on before that.", What, Took);
			}
		}

		~FPause() { End(); }

		FPause(const FPause&) = delete;
		FPause& operator=(const FPause&) = delete;

	private:
		const char* What;
		ULONGLONG Start = 0;
		bool bPaused = false;
	};
}
