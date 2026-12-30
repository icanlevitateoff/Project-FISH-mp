#pragma once

// Writes down where a server crashed. The game leaves no trace on some builds (12.00: exit code 5 and nothing else, 28 December),
// so every bad memory access is noted the moment it happens, with the functions that led there, in %TEMP%\FishMP\faults.txt.
// Some of them are caught afterwards and harmless ("caught a crash" in the server log); the last one before the end is the crash.
// Nothing here allocates memory or uses the logger, because either may be what broke.

#include <Windows.h>
#include <cstdio>

namespace Faults
{
	inline HANDLE File = INVALID_HANDLE_VALUE;
	inline volatile LONG Written = 0;
	inline void* Seen[40] = {};

	inline void Write(const char* Text, int Length)
	{
		DWORD Done = 0;

		if (Length > 0)
			WriteFile(File, Text, Length, &Done, nullptr);
	}

	inline int Describe(char* Out, size_t Size, DWORD64 Address)
	{
		HMODULE Module = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)Address, &Module);

		if (!Module)
			return _snprintf_s(Out, Size, _TRUNCATE, " 0x%llx", Address);

		char Path[MAX_PATH] = {};
		GetModuleFileNameA(Module, Path, MAX_PATH - 1);
		auto Name = strrchr(Path, '\\');
		return _snprintf_s(Out, Size, _TRUNCATE, " %s+0x%llx", Module == GetModuleHandleW(0) ? "exe" : Name ? Name + 1 : Path, Address - (DWORD64)Module);
	}

	// Writes the functions that led to this place, the nearest first.
	inline void WriteCallers(CONTEXT Context)
	{
		char Text[400];

		for (int i = 0; i < 24 && Context.Rip; ++i)
		{
			DWORD64 Base = 0;
			auto Function = RtlLookupFunctionEntry(Context.Rip, &Base, nullptr);

			if (Function)
			{
				void* Data = nullptr;
				DWORD64 Frame = 0;
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, Base, Context.Rip, Function, &Context, &Data, &Frame, nullptr);
			}
			else if (Context.Rsp) // A function without a frame, or a jump to nowhere: the way back is on top of the stack.
			{
				Context.Rip = *(DWORD64*)Context.Rsp;
				Context.Rsp += 8;
			}
			else
				break;

			if (Context.Rip)
				Write(Text, Describe(Text, sizeof(Text), Context.Rip));
		}
	}

	inline LONG CALLBACK OnFault(EXCEPTION_POINTERS* Info)
	{
		auto Record = Info->ExceptionRecord;

		if (Record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION && Record->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION && Record->ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO)
			return EXCEPTION_CONTINUE_SEARCH;

		static thread_local bool bInside = false; // Our own reading of the stack may fail as well.

		if (bInside)
			return EXCEPTION_CONTINUE_SEARCH;

		for (auto Address : Seen)
		{
			if (Address == Record->ExceptionAddress)
				return EXCEPTION_CONTINUE_SEARCH;
		}

		auto Number = InterlockedIncrement(&Written) - 1;

		if (Number >= (LONG)(sizeof(Seen) / sizeof(Seen[0])))
			return EXCEPTION_CONTINUE_SEARCH;

		bInside = true;
		Seen[Number] = Record->ExceptionAddress;

		SYSTEMTIME Now;
		GetLocalTime(&Now);
		char Text[400];
		bool bMemory = Record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && Record->NumberParameters >= 2;
		Write(Text, _snprintf_s(Text, _TRUNCATE, "%02d:%02d:%02d.%03d thread %lu, code %08lx, %s 0x%llx, at", Now.wHour, Now.wMinute, Now.wSecond, Now.wMilliseconds, GetCurrentThreadId(), Record->ExceptionCode,
			!bMemory ? "no address" : Record->ExceptionInformation[0] == 0 ? "reading" : Record->ExceptionInformation[0] == 1 ? "writing" : "running", bMemory ? (unsigned long long)Record->ExceptionInformation[1] : 0ull));
		Write(Text, Describe(Text, sizeof(Text), (DWORD64)Record->ExceptionAddress));
		Write(", called from", 13);

		WriteCallers(*Info->ContextRecord);
		Write("\r\n", 2);
		bInside = false;
		return EXCEPTION_CONTINUE_SEARCH;
	}

	// Who asked the game to quit, and we stop the quit. Its own log only says "NoCallSiteInfo", but every quit goes through one of
	// the functions below, so their callers name the culprit. A listen server would otherwise close itself: on 30.00 the game's own
	// tamper check asks it to quit a few seconds into a match, and older builds relied on the launcher's exit patch. Our own clean
	// shutdowns (tests, watchdog) use TerminateProcess, not this, so swallowing every RequestExit here is safe. FISH allowed this
	// 2026-12-29 (it only disables the game's soft self-close; EAC/Byfron and patched exes stay off limits).
	inline void NoteQuit(bool bForce)
	{
		if (File == INVALID_HANDLE_VALUE)
			return;

		CONTEXT Context;
		RtlCaptureContext(&Context);

		SYSTEMTIME Now;
		GetLocalTime(&Now);
		char Text[300];
		Write(Text, _snprintf_s(Text, _TRUNCATE, "%02d:%02d:%02d.%03d thread %lu, the game was asked to quit (force %d), suppressed so the server stays up, called from", Now.wHour, Now.wMinute, Now.wSecond, Now.wMilliseconds,
			GetCurrentThreadId(), bForce));
		WriteCallers(Context);
		Write("\r\n", 2);
	}

	// FPlatformMisc::RequestExitWithStatus, for 28.00 and 30.00 (their RequestExit ends in it)
	inline void (*RequestExitOriginal)(bool bForce, unsigned char Status, const wchar_t* CallSite) = nullptr;

	inline void RequestExitHook(bool bForce, unsigned char Status, const wchar_t* CallSite)
	{
		NoteQuit(bForce);
		// Don't call RequestExitOriginal: the server keeps running. (void) the unused trampoline.
		(void)RequestExitOriginal; (void)Status; (void)CallSite;
	}

	// FPlatformMisc::RequestExit, for 21.10 to 27.11. (The older ones have no call site, then it's handed on unread.)
	inline void (*PlainRequestExitOriginal)(bool bForce, const wchar_t* CallSite) = nullptr;

	inline void PlainRequestExitHook(bool bForce, const wchar_t* CallSite)
	{
		NoteQuit(bForce);
		// Don't call PlainRequestExitOriginal: the server keeps running.
		(void)PlainRequestExitOriginal; (void)CallSite;
	}

	inline void Install(const char* Build)
	{
		wchar_t Path[MAX_PATH] = {};
		auto Length = GetTempPathW(MAX_PATH - 30, Path);

		if (!Length || Length > MAX_PATH - 30)
			return;

		wcscat_s(Path, L"FishMP");
		CreateDirectoryW(Path, nullptr);
		wcscat_s(Path, L"\\faults.txt");

		// Starts over once it's big, so it never fills the disk.
		WIN32_FILE_ATTRIBUTE_DATA Old{};
		bool bBig = GetFileAttributesExW(Path, GetFileExInfoStandard, &Old) && (Old.nFileSizeHigh || Old.nFileSizeLow > 1024 * 1024);
		File = CreateFileW(Path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, bBig ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (File == INVALID_HANDLE_VALUE)
			return;

		SYSTEMTIME Now;
		GetLocalTime(&Now);
		char Text[300];
		Write(Text, _snprintf_s(Text, _TRUNCATE, "\r\n=== %04d-%02d-%02d %02d:%02d:%02d server started, %s\r\n", Now.wYear, Now.wMonth, Now.wDay, Now.wHour, Now.wMinute, Now.wSecond, Build));
		AddVectoredExceptionHandler(1, OnFault);
	}
}
