// fishmp.dll: one DLL for every Fortnite build, for both the game server and the game client.
//
// The game server has to be compiled twice: once for builds before 20.00 (float vectors) and once for 20.00 and
// later (double vectors, UE5). The client side (the Unreal Engine console unlocker, built with CLIENT_ONLY) is a
// third build. This DLL carries all three inside it as resources. When it is injected it decides whether it is in
// the game server or in a player's client, reads the Fortnite version string from the game's memory, writes the
// matching DLL to %TEMP%\FishMP and loads it.
//
// Server or client, in order of priority:
//   1. -fishmp=server or -fishmp=client on the game's command line (the launcher always passes one)
//   2. the FISHMP_MODE environment variable (same values)
//   3. a guess: -nullrhi, or -nosplash with -nosound (what the launcher passes when hosting), means server
// The value "off" in 1 or 2 makes fishmp.dll do nothing.

#include <Windows.h>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstdarg>
#include <cwctype>

#include <vector>
#include <shellapi.h>

#include "resource.h"
#include "build_info.h"
#include "crashreports.h"

// Which build this is, readable from the file by the launcher (it shows it in the server box) and logged on load.
// Format: FISHMP_BUILD:<channel>:<commit>:<UTC build date and time>
extern "C" __declspec(dllexport) const char FishMPBuild[] = "FISHMP_BUILD:" FISHMP_CHANNEL ":" FISHMP_COMMIT ":" __DATE__ " " __TIME__;

namespace
{
	HMODULE LoaderModule = nullptr;

	void Log(const char* Format, ...)
	{
		char Buffer[512];
		va_list Args;
		va_start(Args, Format);
		vsnprintf(Buffer, sizeof(Buffer), Format, Args);
		va_end(Args);
		OutputDebugStringA(Buffer);

		wchar_t TempPath[MAX_PATH];
		GetTempPathW(MAX_PATH, TempPath);
		std::wstring LogPath = std::wstring(TempPath) + L"FishMP\\loader.log";

		FILE* File = nullptr;
		if (_wfopen_s(&File, LogPath.c_str(), L"a") == 0 && File)
		{
			fprintf(File, "%s\n", Buffer);
			fclose(File);
		}
	}

	enum class EMode
	{
		Server,
		Client,
		Off,
		Unknown
	};

	const char* ModeName(EMode Mode)
	{
		switch (Mode)
		{
		case EMode::Server: return "server";
		case EMode::Client: return "client";
		case EMode::Off: return "off";
		default: return "unknown";
		}
	}

	std::wstring Lower(std::wstring Value)
	{
		for (auto& C : Value)
			C = (wchar_t)towlower(C);

		return Value;
	}

	EMode ParseMode(std::wstring Value)
	{
		Value = Lower(Value);

		// Trim quotes and spaces
		while (!Value.empty() && (Value.back() == L'"' || Value.back() == L' '))
			Value.pop_back();

		while (!Value.empty() && (Value.front() == L'"' || Value.front() == L' '))
			Value.erase(Value.begin());

		if (Value == L"server" || Value == L"host" || Value == L"gameserver")
			return EMode::Server;

		if (Value == L"client" || Value == L"game" || Value == L"console")
			return EMode::Client;

		if (Value == L"off" || Value == L"none" || Value == L"disabled")
			return EMode::Off;

		return EMode::Unknown;
	}

	// The command line split into lowercase arguments (quotes handled by Windows).
	std::vector<std::wstring> GetArguments()
	{
		std::vector<std::wstring> Result;
		int Count = 0;

		if (LPWSTR* Arguments = CommandLineToArgvW(GetCommandLineW(), &Count))
		{
			for (int i = 1; i < Count; ++i)
				Result.push_back(Lower(Arguments[i]));

			LocalFree(Arguments);
		}

		return Result;
	}

	bool HasArgument(const std::vector<std::wstring>& Arguments, const wchar_t* Name)
	{
		for (auto& Argument : Arguments)
		{
			if (Argument == Name)
				return true;
		}

		return false;
	}

	EMode DetectMode(const char*& Reason)
	{
		auto Arguments = GetArguments();
		static const std::wstring Prefix = L"-fishmp=";

		for (auto& Argument : Arguments)
		{
			if (Argument.rfind(Prefix, 0) == 0)
			{
				EMode Mode = ParseMode(Argument.substr(Prefix.size()));

				if (Mode != EMode::Unknown)
				{
					Reason = "-fishmp on the command line";
					return Mode;
				}
			}
		}

		wchar_t Environment[64] = {};

		if (GetEnvironmentVariableW(L"FISHMP_MODE", Environment, 64) > 0)
		{
			EMode Mode = ParseMode(Environment);

			if (Mode != EMode::Unknown)
			{
				Reason = "the FISHMP_MODE environment variable";
				return Mode;
			}
		}

		Reason = "a guess from the launch arguments (pass -fishmp=server or -fishmp=client to choose)";

		if (HasArgument(Arguments, L"-nullrhi") || (HasArgument(Arguments, L"-nosplash") && HasArgument(Arguments, L"-nosound")))
			return EMode::Server;

		return EMode::Client;
	}

	// Parses the number after "++Fortnite+Release-" (e.g. "26.30" from "++Fortnite+Release-26.30-CL-28688692").
	double ParseVersion(const char* Start, size_t Available)
	{
		char Digits[16] = {};
		size_t Count = 0;

		for (size_t i = 0; i < Available && Count < sizeof(Digits) - 1; ++i)
		{
			char C = Start[i];

			if ((C >= '0' && C <= '9') || C == '.')
				Digits[Count++] = C;
			else
				break;
		}

		return Count ? atof(Digits) : 0.0;
	}

	// Looks for "++Fortnite+Release-" (ANSI or UTF-16) in the game executable's image.
	double DetectFortniteVersion()
	{
		auto Base = (const unsigned char*)GetModuleHandleW(nullptr);

		if (!Base)
			return 0;

		auto Dos = (const IMAGE_DOS_HEADER*)Base;
		auto Nt = (const IMAGE_NT_HEADERS*)(Base + Dos->e_lfanew);
		size_t Size = Nt->OptionalHeader.SizeOfImage;

		static const char Needle[] = "++Fortnite+Release-";
		const size_t NeedleLength = sizeof(Needle) - 1;

		auto Section = IMAGE_FIRST_SECTION(Nt);

		for (WORD s = 0; s < Nt->FileHeader.NumberOfSections; ++s, ++Section)
		{
			// Only readable, initialised data and code sections.
			if (!(Section->Characteristics & IMAGE_SCN_MEM_READ))
				continue;

			auto Start = Base + Section->VirtualAddress;
			size_t Length = (std::min)((size_t)Section->Misc.VirtualSize, Size - Section->VirtualAddress);

			for (size_t i = 0; i + NeedleLength * 2 + 8 < Length; ++i)
			{
				if (Start[i] != '+')
					continue;

				// ANSI
				if (memcmp(Start + i, Needle, NeedleLength) == 0)
				{
					double Version = ParseVersion((const char*)Start + i + NeedleLength, 12);

					if (Version > 0)
						return Version;
				}

				// UTF-16
				bool bWide = true;

				for (size_t c = 0; c < NeedleLength; ++c)
				{
					if (Start[i + c * 2] != (unsigned char)Needle[c] || Start[i + c * 2 + 1] != 0)
					{
						bWide = false;
						break;
					}
				}

				if (bWide)
				{
					char Narrow[16] = {};
					auto Wide = Start + i + NeedleLength * 2;

					for (size_t c = 0; c < sizeof(Narrow) - 1 && Wide[c * 2 + 1] == 0; ++c)
						Narrow[c] = (char)Wide[c * 2];

					double Version = ParseVersion(Narrow, sizeof(Narrow));

					if (Version > 0)
						return Version;
				}
			}
		}

		return 0;
	}

	bool ExtractResource(int ResourceId, const std::wstring& OutPath)
	{
		HRSRC Resource = FindResourceW(LoaderModule, MAKEINTRESOURCEW(ResourceId), RT_RCDATA);

		if (!Resource)
			return false;

		HGLOBAL Loaded = LoadResource(LoaderModule, Resource);
		DWORD Size = SizeofResource(LoaderModule, Resource);
		void* Data = Loaded ? LockResource(Loaded) : nullptr;

		if (!Data || !Size)
			return false;

		HANDLE File = CreateFileW(OutPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (File == INVALID_HANDLE_VALUE)
			return false;

		DWORD Written = 0;
		BOOL bOk = WriteFile(File, Data, Size, &Written, nullptr);
		CloseHandle(File);

		return bOk && Written == Size;
	}

	DWORD WINAPI LoaderThread(LPVOID)
	{
		wchar_t TempPath[MAX_PATH];
		GetTempPathW(MAX_PATH, TempPath);
		std::wstring Folder = std::wstring(TempPath) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);

		const char* Reason = "";
		EMode Mode = DetectMode(Reason);
		Log("[FishMP] Build %s", FishMPBuild + 13);
		Log("[FishMP] Running as %s (from %s)", ModeName(Mode), Reason);

		if (Mode == EMode::Off)
			return 0;

		CrashReports::Block(Log);

		double Version = DetectFortniteVersion();
		bool bAboveS20 = Version >= 20.0;

		if (Version > 0)
			Log("[FishMP] Detected Fortnite %.2f", Version);
		else
			Log("[FishMP] Could not find the Fortnite version, assuming a build before 20.00");

		int ResourceId = 0;
		std::wstring Suffix;

		if (Mode == EMode::Client)
		{
			// The console unlocker is one build for every version.
			Log("[FishMP] Loading the console");
			ResourceId = IDR_CONSOLE;
			Suffix = L"-console.dll";
		}
		else
		{
			Log(bAboveS20 ? "[FishMP] Loading the 20.00+ server" : "[FishMP] Loading the pre-20.00 server");
			ResourceId = bAboveS20 ? IDR_SERVER_ABOVE_S20 : IDR_SERVER_BELOW_S20;
			Suffix = bAboveS20 ? L"-s20.dll" : L".dll";
		}

		// A per-process file name, so two games on one PC (a server and a client) don't fight over the same file.
		std::wstring OutPath = Folder + L"\\" + (Mode == EMode::Client ? L"client-" : L"server-") + std::to_wstring(GetCurrentProcessId()) + Suffix;

		if (!ExtractResource(ResourceId, OutPath))
		{
			DWORD Error = GetLastError();
			Log("[FishMP] Failed to extract %s (error %lu)", Mode == EMode::Client ? "the console DLL" : "the server DLL", Error);

			// Never interrupt a player's client with a dialog: the console is optional.
			if (Mode == EMode::Server)
				MessageBoxA(nullptr, "FishMP could not unpack the game server DLL. See %TEMP%\\FishMP\\loader.log.", "FishMP", MB_ICONERROR);

			return 1;
		}

		if (!LoadLibraryW(OutPath.c_str()))
		{
			DWORD Error = GetLastError();
			Log("[FishMP] LoadLibrary failed (error %lu)", Error);

			if (Mode == EMode::Server)
				MessageBoxA(nullptr, "FishMP could not load the game server DLL. See %TEMP%\\FishMP\\loader.log.", "FishMP", MB_ICONERROR);

			return 1;
		}

		Log(Mode == EMode::Client ? "[FishMP] Console loaded" : "[FishMP] Server loaded");
		return 0;
	}
}

BOOL APIENTRY DllMain(HMODULE Module, DWORD Reason, LPVOID)
{
	if (Reason == DLL_PROCESS_ATTACH)
	{
		LoaderModule = Module;
		DisableThreadLibraryCalls(Module);

		// Never load another DLL from inside DllMain (loader lock).
		if (HANDLE Thread = CreateThread(nullptr, 0, LoaderThread, nullptr, 0, nullptr))
			CloseHandle(Thread);
	}

	return TRUE;
}
