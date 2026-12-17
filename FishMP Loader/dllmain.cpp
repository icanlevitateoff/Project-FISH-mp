// FishMP loader: one DLL for every Fortnite build.
//
// The game server has to be compiled twice: once for builds before 20.00 (float vectors) and once for 20.00 and
// later (double vectors, UE5). This loader carries both builds inside it as resources. When it is injected it reads
// the Fortnite version string from the game's memory, writes the matching server DLL to %TEMP%\FishMP and loads it.

#include <Windows.h>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

#include "resource.h"

namespace
{
	HMODULE LoaderModule = nullptr;

	void Log(const char* Format, double Value = 0)
	{
		char Buffer[512];
		snprintf(Buffer, sizeof(Buffer), Format, Value);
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

		double Version = DetectFortniteVersion();
		bool bAboveS20 = Version >= 20.0;

		if (Version > 0)
			Log("[FishMP loader] Detected Fortnite %.2f", Version);
		else
			Log("[FishMP loader] Could not find the Fortnite version, assuming a build before 20.00");

		Log(bAboveS20 ? "[FishMP loader] Loading the 20.00+ server" : "[FishMP loader] Loading the pre-20.00 server");

		// A per-process file name, so two servers on one PC don't fight over the same file.
		std::wstring OutPath = Folder + L"\\server-" + std::to_wstring(GetCurrentProcessId()) + (bAboveS20 ? L"-s20.dll" : L".dll");

		if (!ExtractResource(bAboveS20 ? IDR_SERVER_ABOVE_S20 : IDR_SERVER_BELOW_S20, OutPath))
		{
			Log("[FishMP loader] Failed to extract the server DLL (error %.0f)", (double)GetLastError());
			MessageBoxA(nullptr, "FishMP could not unpack the game server DLL. See %TEMP%\\FishMP\\loader.log.", "FishMP", MB_ICONERROR);
			return 1;
		}

		if (!LoadLibraryW(OutPath.c_str()))
		{
			Log("[FishMP loader] LoadLibrary failed (error %.0f)", (double)GetLastError());
			MessageBoxA(nullptr, "FishMP could not load the game server DLL. See %TEMP%\\FishMP\\loader.log.", "FishMP", MB_ICONERROR);
			return 1;
		}

		Log("[FishMP loader] Server loaded");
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
