#pragma once

// Is this server playing a test match without a player (-fishtest)? See botmatch.h, which plays and judges it.

#include "Vector.h"
#include <Windows.h>
#include <string>
#include <vector>

namespace TestMode
{
	inline bool IsOn()
	{
		static const bool bOn = std::string(GetCommandLineA()).find("-fishtest") != std::string::npos;
		return bOn;
	}

	// Where three of the bots are. In a test match the map's cars, animals and so on, which wait for a player, come for them instead.
	inline std::vector<FVector> Places;

	// What a bot is doing, for the log. walk11.h fills it in.
	inline std::string (*DescribeBot)(void* Controller) = nullptr;

	// The match may start without a player. A while after loading, when one would have arrived.
	inline bool CanStart()
	{
		static const ULONGLONG First = GetTickCount64();
		return IsOn() && GetTickCount64() - First > 20000;
	}
}
