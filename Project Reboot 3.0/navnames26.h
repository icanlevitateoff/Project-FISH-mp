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
	inline void Search()
	{
		constexpr int BlockSize = 0x20000, MaxShown = 80;
		auto Pool = (uint8*)__int64(GetModuleHandleW(0)) + 0x0EAD7A40;
		auto Last = *(uint32*)(Pool + 8);
		int Names = 0, Found = 0;
		std::string Text;

		if (Last >= 8192)
			return;

		for (uint32 i = 0; i <= Last; ++i)
		{
			auto Block = *(uint8**)(Pool + 0x10 + i * 8ull);

			if (!Block || IsBadReadPtr(Block, BlockSize))
				continue;

			for (int Offset = 0; Offset + 2 < BlockSize;)
			{
				auto Header = *(uint16*)(Block + Offset);
				int Length = Header >> 6;
				bool bWide = Header & 1;
				int Bytes = 2 + Length * (bWide ? 2 : 1);

				if (!Length || Offset + Bytes > BlockSize) // the rest is unused
					break;

				++Names;

				if (!bWide)
				{
					std::string Name((char*)Block + Offset + 2, Length), Lower = Name;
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

		LOG_INFO(LogAI, "NavNames: {} of {} names are about navmeshes:{}", Found, Names, Text);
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

		bDone = true;
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { Search(); }, nullptr, &Address))
			LOG_WARN(LogAI, "NavNames: caught a crash while searching.");
	}
}
