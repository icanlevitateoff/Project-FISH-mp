#pragma once

#include <Windows.h>
#include <cstdlib>
#include <string>

// The UDP port players join on: -port=N on the command line, which the launcher passes, or else 7777.
inline int FindGamePort(const std::string& CommandLine)
{
	std::string Text = " " + CommandLine;

	for (auto& Character : Text)
	{
		if (Character >= 'A' && Character <= 'Z')
			Character += 'a' - 'A';
	}

	auto Start = Text.find(" -port=");
	int Port = Start == std::string::npos ? 0 : std::atoi(Text.c_str() + Start + 7);
	return Port > 1 && Port <= 65535 ? Port : 7777;
}

inline int GetGamePort()
{
	static const int Port = FindGamePort(GetCommandLineA());
	return Port;
}
