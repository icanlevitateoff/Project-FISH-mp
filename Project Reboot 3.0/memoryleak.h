#pragma once

// Builds before 11.00 leak memory every frame on private servers (4.5: 55 to 60 MB/s). Switches off the function behind it, by
// making it return at once. Reboot Launcher did the same with a separate memory.dll, for the server and the player's game.

#include <Windows.h>
#include <format>
#include <string>
#include "log.h"
#include "inc.h"

namespace MemoryLeak
{
	inline uint8* FindFunction(int& Matches)
	{
		constexpr int Any = -1;
		constexpr int Pattern[] = { 0x48, 0x89, 0x5C, 0x24, Any, 0x57, 0x48, 0x83, 0xEC, Any, 0x48, 0x8B, 0x01, 0x4C, 0x8B, 0xC2, 0x48, 0x8D, 0x54, 0x24, Any };
		constexpr size_t Length = sizeof(Pattern) / sizeof(Pattern[0]);

		auto Base = (uint8*)GetModuleHandleW(0);
		auto Headers = (IMAGE_NT_HEADERS*)(Base + ((IMAGE_DOS_HEADER*)Base)->e_lfanew);
		auto End = Base + Headers->OptionalHeader.SizeOfImage;
		uint8* First = nullptr;
		MEMORY_BASIC_INFORMATION Region{};

		for (auto At = Base; At < End && VirtualQuery(At, &Region, sizeof(Region)); At = (uint8*)Region.BaseAddress + Region.RegionSize)
		{
			constexpr DWORD ReadableCode = PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

			if (Region.State != MEM_COMMIT || !(Region.Protect & ReadableCode) || (Region.Protect & PAGE_GUARD))
				continue;

			auto RegionEnd = (uint8*)Region.BaseAddress + Region.RegionSize;

			for (auto Code = At; Code + Length <= RegionEnd; ++Code)
			{
				size_t i = 0;

				while (i < Length && (Pattern[i] == Any || Code[i] == Pattern[i]))
					++i;

				if (i == Length && ++Matches == 1)
					First = Code;
			}
		}

		return First;
	}

	inline void Fix()
	{
		if (Fortnite_Version >= 11)
			return;

		int Matches = 0;
		auto Code = FindFunction(Matches);

		if (!Code)
		{
			LOG_WARN(LogDev, "Memory leak: the function wasn't found on {}, nothing changed.", Fortnite_Version);
			return;
		}

		std::string Bytes;

		for (int i = 0; i < 48; ++i)
			Bytes += std::format(" {:02x}", Code[i]);

		DWORD Old = 0;

		if (!VirtualProtect(Code, 1, PAGE_EXECUTE_READWRITE, &Old))
		{
			LOG_WARN(LogDev, "Memory leak: could not change the code (error {}).", GetLastError());
			return;
		}

		*Code = 0xC3; // ret
		VirtualProtect(Code, 1, Old, &Old);
		FlushInstructionCache(GetCurrentProcess(), Code, 1);
		LOG_INFO(LogDev, "Memory leak: switched off the function at 0x{:x} ({} matches, the first one is used), which was{}.", (uint64)(Code - (uint8*)GetModuleHandleW(0)), Matches, Bytes);
	}
}
