#pragma once

// 26.30: does the map hold pieces of the game's own finished navmesh? A client build skips them while loading, but their names are read
// with the rest of a map piece. So the names the game knows are searched once, some time into the first match. Lines start with "NavNames:".
// The table's place and layout were read in the exe (FName::ToString at 0xD30304).

#include "reboot.h"
#include "fishbots.h"
#include <algorithm>
#include <format>
#include <string>

namespace NavNames26
{
	inline int Block = 0, Names = 0, Found = 0;
	inline std::string Text;

	// Looks through one block of the table. The text in it is scrambled (a plain read found none of a million names, not even the
	// navmesh class's own), so the game is asked for every name.
	inline void SearchBlock()
	{
		constexpr int BlockSize = 0x20000, MaxShown = 80;
		auto Data = *(uint8**)((uint8*)__int64(GetModuleHandleW(0)) + 0x0EAD7A40 + 0x10 + Block * 8ull);

		if (!Data || IsBadReadPtr(Data, BlockSize))
			return;

		for (int Offset = 0; Offset + 10 < BlockSize;)
		{
			auto Header = *(uint16*)(Data + Offset);
			int Length = Header >> 6;

			if (!Length)
			{
				uint64 Numbered = 0; // A name with a number: which name, and the number.
				memcpy(&Numbered, Data + Offset + 2, sizeof(Numbered));

				if (!Numbered) // The rest is unused.
					break;

				Offset += 10;
				continue;
			}

			bool bWide = Header & 1;
			int Bytes = 2 + Length * (bWide ? 2 : 1);

			if (Offset + Bytes > BlockSize)
				break;

			++Names;

			if (!bWide && Length >= 7)
			{
				auto Name = FName((uint32)Block << 16 | (uint32)(Offset / 2)).ToString();
				auto Lower = Name;
				std::transform(Lower.begin(), Lower.end(), Lower.begin(), [](unsigned char Char) { return (char)std::tolower(Char); });

				for (auto Word : { "navmesh", "navigationdata", "navdata" })
				{
					if (Lower.find(Word) == std::string::npos)
						continue;

					if (++Found <= MaxShown)
						Text += " " + Name;

					break;
				}
			}

			Offset += (Bytes + 1) & ~1;
		}
	}

	inline void Tick(float Time, bool bInMatch)
	{
		static float Start = -1.f;
		static bool bDone = false;

		if (bDone || !bInMatch || !RvaOnBuild(26.30, 0x0EAD7A40))
			return;

		if (Start < 0.f || Time < Start)
			Start = Time;

		if (Time < Start + 180.f) // Then players and bots have loaded much of the map.
			return;

		// One block (a few thousand names) each time, so the server doesn't stall.
		int Last = *(int*)((uint8*)__int64(GetModuleHandleW(0)) + 0x0EAD7A40 + 8);
		void* Address = nullptr;

		if (Last < 0 || Last >= 8192)
		{
			bDone = true;
			return;
		}

		if (!FishBots::RunGuarded([](void*) { SearchBlock(); }, nullptr, &Address))
		{
			bDone = true;
			LOG_WARN(LogAI, "NavNames: caught a crash while searching block {}.", Block);
			return;
		}

		if (++Block <= Last)
			return;

		bDone = true;
		LOG_INFO(LogAI, "NavNames: {} of {} names are about navmeshes:{}{}", Found, Names, Text, Found ? "" : " (the search itself failed: the class's own name should be here)");
	}
}
