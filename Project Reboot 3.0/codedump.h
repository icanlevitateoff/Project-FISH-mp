#pragma once

// Saves the running game's exe image as it is in memory. Some older builds have their code packed on disk, and it is only readable
// once the game runs. The file goes to %TEMP%\FishMP and is laid out by RVA: file offset = address - module base.

#include "reboot.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <vector>

namespace CodeDump
{
	inline bool ReadPage(const void* From, void* To, size_t Size)
	{
		__try
		{
			memcpy(To, From, Size);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline void Save()
	{
		auto Base = (uint8*)GetModuleHandleW(0);
		auto Headers = (IMAGE_NT_HEADERS*)(Base + ((IMAGE_DOS_HEADER*)Base)->e_lfanew);
		size_t ImageSize = Headers->OptionalHeader.SizeOfImage, Unreadable = 0;
		constexpr size_t PageSize = 0x1000;

		std::error_code Error;
		auto Folder = std::filesystem::temp_directory_path(Error) / "FishMP";
		std::filesystem::create_directories(Folder, Error);
		auto Path = Folder / std::format("code-{:.2f}.bin", Fortnite_Version);
		std::ofstream File(Path, std::ios::binary | std::ios::trunc);

		if (!File)
		{
			LOG_ERROR(LogDev, "Code dump: can't write {}.", Path.string());
			return;
		}

		std::vector<char> Page(PageSize);

		for (size_t Offset = 0; Offset < ImageSize; Offset += PageSize)
		{
			if (!ReadPage(Base + Offset, Page.data(), PageSize))
			{
				std::fill(Page.begin(), Page.end(), (char)0);
				++Unreadable;
			}

			File.write(Page.data(), PageSize);
		}

		File.close();
		LOG_INFO(LogDev, "Code dump: {} to {}, {} MB, {} unreadable pages, module base 0x{:x}.", File ? "saved" : "FAILED to save", Path.string(), ImageSize >> 20, Unreadable, (uint64)Base);
	}
}
