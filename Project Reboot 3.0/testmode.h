#pragma once

// Is this server playing a test match without a player (-fishtest)? See botmatch.h, which plays and judges it.

#include <Windows.h>
#include <string>

namespace TestMode
{
	inline bool IsOn()
	{
		static const bool bOn = std::string(GetCommandLineA()).find("-fishtest") != std::string::npos;
		return bOn;
	}

	// The match may start without a player. A while after loading, when one would have arrived.
	inline bool CanStart()
	{
		static const ULONGLONG First = GetTickCount64();
		return IsOn() && GetTickCount64() - First > 20000;
	}
}
