#pragma once

// Keeps the game's crash reports on this PC. Fortnite's crash reporter (CrashReportClient.exe) sends Epic the whole game log and a
// user ID when the game crashes or closes in an unusual way, so also at the end of our automated tests (27.11, 30 December).
// Two ways, for every version:
//   - Older builds start the reporter once they have crashed and written their files: that start is refused.
//   - Newer ones start it with the game, before this DLL is there, and it writes the files itself. It stays, but the address it sends
//     to is replaced in its memory by one that can't exist (.invalid is reserved for that). If that doesn't work, it's closed.

#include <Windows.h>
#include <TlHelp32.h>
#include <cstring>
#include <vector>

namespace CrashReports
{
	constexpr char Host[] = "datarouter.ol.epicgames.com";
	constexpr char Nowhere[] = "kept-on-this-pc-now.invalid";
	static_assert(sizeof(Host) == sizeof(Nowhere), "it has to fit in the same place");
	constexpr size_t Length = sizeof(Host) - 1;

	using LogFn = void (*)(const char* Format, ...);
	inline LogFn Log = nullptr;

	// Doesn't allocate anything, because it may run in a game that is crashing.
	inline bool IsReporter(const wchar_t* Text)
	{
		static const wchar_t Name[] = L"crashreportclient";

		for (; Text && *Text; ++Text)
		{
			size_t i = 0;

			while (Name[i] && (Text[i] >= L'A' && Text[i] <= L'Z' ? Text[i] + 32 : Text[i]) == Name[i])
				++i;

			if (!Name[i])
				return true;
		}

		return false;
	}

	inline decltype(&CreateProcessW) CreateProcessOriginal = nullptr;

	inline BOOL WINAPI CreateProcessHook(LPCWSTR Program, LPWSTR CommandLine, LPSECURITY_ATTRIBUTES ProcessSecurity, LPSECURITY_ATTRIBUTES ThreadSecurity, BOOL bInherit,
		DWORD Flags, LPVOID Environment, LPCWSTR Folder, LPSTARTUPINFOW Startup, LPPROCESS_INFORMATION Result)
	{
		if (IsReporter(Program) || IsReporter(CommandLine))
		{
			SetLastError(ERROR_ACCESS_DENIED);
			return FALSE;
		}

		return CreateProcessOriginal(Program, CommandLine, ProcessSecurity, ThreadSecurity, bInherit, Flags, Environment, Folder, Startup, Result);
	}

	// Puts our function in the game's table of Windows functions.
	inline bool RefuseStarts()
	{
		auto Base = (unsigned char*)GetModuleHandleW(nullptr);
		auto Kernel = GetModuleHandleW(L"kernel32.dll");
		auto Wanted = Kernel ? (void*)GetProcAddress(Kernel, "CreateProcessW") : nullptr;

		if (!Base || !Wanted)
			return false;

		auto Nt = (IMAGE_NT_HEADERS*)(Base + ((IMAGE_DOS_HEADER*)Base)->e_lfanew);
		auto& Directory = Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

		if (!Directory.VirtualAddress || !Directory.Size)
			return false;

		CreateProcessOriginal = (decltype(CreateProcessOriginal))Wanted;
		bool bDone = false;

		for (auto Import = (IMAGE_IMPORT_DESCRIPTOR*)(Base + Directory.VirtualAddress); Import->Name && Import->FirstThunk; ++Import)
		{
			for (auto Slot = (void**)(Base + Import->FirstThunk); *Slot; ++Slot)
			{
				DWORD Old = 0;

				if (*Slot != Wanted || !VirtualProtect(Slot, sizeof(*Slot), PAGE_READWRITE, &Old))
					continue;

				*Slot = (void*)CreateProcessHook;
				VirtualProtect(Slot, sizeof(*Slot), Old, &Old);
				bDone = true;
			}
		}

		return bDone;
	}

	inline DWORD FindReporter()
	{
		DWORD Found = 0;
		HANDLE List = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

		if (List == INVALID_HANDLE_VALUE)
			return 0;

		PROCESSENTRY32W Entry{};
		Entry.dwSize = sizeof(Entry);

		// Only the one this game started, never another program's.
		for (BOOL bMore = Process32FirstW(List, &Entry); bMore && !Found; bMore = Process32NextW(List, &Entry))
		{
			if (Entry.th32ParentProcessID == GetCurrentProcessId() && IsReporter(Entry.szExeFile))
				Found = Entry.th32ProcessID;
		}

		CloseHandle(List);
		return Found;
	}

	inline bool Overwrite(HANDLE Process, unsigned char* At, const void* Text, size_t Size)
	{
		SIZE_T Written = 0;

		if (WriteProcessMemory(Process, At, Text, Size, &Written) && Written == Size)
			return true;

		DWORD Old = 0;

		if (!VirtualProtectEx(Process, At, Size, PAGE_READWRITE, &Old))
			return false;

		bool bOk = WriteProcessMemory(Process, At, Text, Size, &Written) && Written == Size;
		VirtualProtectEx(Process, At, Size, Old, &Old);
		return bOk;
	}

	// Replaces the address everywhere in the reporter's memory. Returns how many were replaced; Failed counts the ones that stayed.
	inline int ReplaceAddress(HANDLE Process, int& Failed)
	{
		constexpr size_t Step = 1024 * 1024, Overlap = Length * 2;
		wchar_t WideHost[Length], WideNowhere[Length];

		for (size_t i = 0; i < Length; ++i)
		{
			WideHost[i] = (wchar_t)Host[i];
			WideNowhere[i] = (wchar_t)Nowhere[i];
		}

		std::vector<unsigned char> Buffer(Step + Overlap);
		MEMORY_BASIC_INFORMATION Region{};
		int Replaced = 0;
		Failed = 0;

		for (unsigned char* At = nullptr; VirtualQueryEx(Process, At, &Region, sizeof(Region)); At = (unsigned char*)Region.BaseAddress + Region.RegionSize)
		{
			if (Region.State != MEM_COMMIT || Region.Type == MEM_MAPPED || (Region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
				continue;

			for (size_t Offset = 0; Offset < Region.RegionSize; Offset += Step)
			{
				auto From = (unsigned char*)Region.BaseAddress + Offset;
				size_t Size = Region.RegionSize - Offset < Buffer.size() ? Region.RegionSize - Offset : Buffer.size();
				SIZE_T Read = 0;

				if (!ReadProcessMemory(Process, From, Buffer.data(), Size, &Read))
					continue;

				for (size_t i = 0; i + Length <= Read; ++i)
				{
					if (Buffer[i] != 'd')
						continue;

					bool bWide = i + Length * 2 <= Read && memcmp(&Buffer[i], WideHost, Length * 2) == 0;

					if (!bWide && memcmp(&Buffer[i], Host, Length) != 0)
						continue;

					// The one in the overlap is found again in the next step, unless it's replaced here already.
					bool bOk = bWide ? Overwrite(Process, From + i, WideNowhere, Length * 2) : Overwrite(Process, From + i, Nowhere, Length);
					++(bOk ? Replaced : Failed);
				}
			}
		}

		return Replaced;
	}

	inline DWORD WINAPI Watch(LPVOID)
	{
		DWORD Known = 0;
		int Total = 0, Looks = 0;

		// It may still be starting, or read the address again later, so look often at first and then once a minute.
		for (int Round = 0;; ++Round)
		{
			DWORD Id = FindReporter();

			if (Id != Known)
			{
				Known = Id;
				Total = Looks = 0;
			}

			if (!Id && Round == 12)
				Log("[FishMP] Crash reports: this version runs no reporter beside the game");

			if (Id)
			{
				int Replaced = 0, Failed = 0;
				HANDLE Process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_TERMINATE, FALSE, Id);

				if (Process)
				{
					Replaced = ReplaceAddress(Process, Failed);

					if (Replaced > 0 && Total == 0)
						Log("[FishMP] Crash reports: they stay on this PC, Epic's address is gone from the reporter (%d places)", Replaced);

					Total += Replaced;

					if (Failed > 0 || (Total == 0 && ++Looks >= 6))
					{
						bool bClosed = TerminateProcess(Process, 0) != 0;
						Log("[FishMP] Crash reports: could not change the reporter's address, so it was closed (%s)", bClosed ? "done" : "that failed too, it may still send reports");
						Total = 1; // Say so only once.
					}

					CloseHandle(Process);
				}
				else if (++Looks == 1)
					Log("[FishMP] Crash reports: could not open the reporter (error %lu), it may still send reports", GetLastError());
			}

			Sleep(Round < 12 ? 5000 : 60000);
		}
	}

	inline void Block(LogFn LogFunction)
	{
		Log = LogFunction;
		Log("[FishMP] Crash reports: starting the reporter is %s", RefuseStarts() ? "refused" : "not refused, the game starts programs in another way");

		if (HANDLE Thread = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr))
			CloseHandle(Thread);
	}
}
