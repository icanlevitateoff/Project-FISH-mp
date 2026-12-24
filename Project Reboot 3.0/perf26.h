#pragma once

// Where the server's time goes. Every 30 seconds one line says how long our own parts and the game itself take per frame,
// and a few times per match a second thread notes what the game thread is running, to name the game's slowest functions.
// Off with -noperf on the server's command line.

#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>
#include "log.h"
#include "watchdog26.h"

namespace Perf26
{
	enum EPart { Phases, Bots, Replication, Flush, Listing /* part of Replication */, PartCount };

	inline int Listed = 0; // actors considered for sending, all frames of the window

	using FClock = std::chrono::steady_clock;

	inline double Total[PartCount]{}, Longest[PartCount]{}, Worst = 0;
	inline int Frames = 0;
	inline FClock::time_point WindowStart, LastFrame;

	inline bool IsOff()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noperf") != std::string::npos;
		return bOff;
	}

	inline double MsSince(FClock::time_point Start) { return std::chrono::duration<double, std::milli>(FClock::now() - Start).count(); }

	// Adds the time until the end of the block to a part.
	struct FScope
	{
		EPart Part;
		FClock::time_point Start = FClock::now();

		FScope(EPart InPart) : Part(InPart) {}
		~FScope()
		{
			double Time = MsSince(Start);
			Total[Part] += Time;
			Longest[Part] = (std::max)(Longest[Part], Time);
		}
	};

	// 250 looks at the game thread, 20 ms apart. Counts each function once per look, however deep it is.
	inline DWORD WINAPI Sample(LPVOID)
	{
		auto Thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, Watchdog26::GameThread);

		if (!Thread)
			return 0;

		auto Base = (ULONG64)GetModuleHandleW(0);
		std::unordered_map<unsigned, int> Counts, TopCounts;
		int Looks = 0;

		for (int i = 0; i < 250; ++i)
		{
			Sleep(20);
			unsigned Stack[120];
			int Count = Watchdog26::ReadStack(Thread, Stack, 120);

			if (Count <= 0)
				continue;

			++Looks;
			std::vector<unsigned> Seen;

			for (int j = 0; j < Count; ++j)
			{
				DWORD64 ImageBase = 0;
				auto Function = RtlLookupFunctionEntry(Base + Stack[j], &ImageBase, nullptr);

				if (!Function || ImageBase != Base) // j 0 is often in another module, such as the system's
					continue;

				unsigned Start = Function->BeginAddress;

				if (j == 0)
					++TopCounts[Start];

				if (std::find(Seen.begin(), Seen.end(), Start) == Seen.end())
					Seen.push_back(Start);
			}

			for (auto Start : Seen)
				++Counts[Start];
		}

		CloseHandle(Thread);

		if (!Looks)
			return 0;

		auto Describe = [&](const std::unordered_map<unsigned, int>& Map, size_t Max) {
			std::vector<std::pair<unsigned, int>> List(Map.begin(), Map.end());
			std::sort(List.begin(), List.end(), [](auto& A, auto& B) { return A.second > B.second; });
			std::string Text;

			for (size_t i = 0; i < List.size() && i < Max; ++i)
				Text += std::format(" {:x}:{}%", List[i].first, List[i].second * 100 / Looks);

			return Text;
		};

		LOG_INFO(LogDev, "Perf: {} looks, functions on the stack:{}.", Looks, Describe(Counts, 70));
		LOG_INFO(LogDev, "Perf: functions running:{}.", Describe(TopCounts, 25));
		return 0;
	}

	// Once per server frame, from the game thread.
	inline void Frame(int Players, int Bots)
	{
		auto Time = FClock::now();

		if (WindowStart == FClock::time_point{})
			WindowStart = LastFrame = Time;

		Worst = (std::max)(Worst, std::chrono::duration<double, std::milli>(Time - LastFrame).count());
		LastFrame = Time;
		++Frames;
		double Window = std::chrono::duration<double, std::milli>(Time - WindowStart).count();

		if (Window < 30000)
			return;

		double PerFrame = Window / Frames, Ours = 0;

		for (auto& Part : Total)
		{
			Part /= Frames;
			Ours += Part;
		}

		Ours -= Total[Listing];

		static int Lines = 0, Samples = 0;

		if (!IsOff() && Players > 0)
		{
			LOG_INFO(LogDev, "Perf: {:.1f} fps, {:.1f} ms per frame (worst {:.0f}): match phases {:.1f}, bots {:.1f}, sending to players {:.1f} (finding what to send {:.1f}, {} actors), network flush {:.1f}, the game and waiting {:.1f}. {} bots.",
				1000 / PerFrame, PerFrame, Worst, Total[Phases], Total[Perf26::Bots], Total[Replication], Total[Listing], Listed / Frames, Total[Flush], PerFrame - Ours, Bots);
			LOG_INFO(LogDev, "Perf: longest at once: match phases {:.0f} ms, bots {:.0f}, sending {:.0f}, network flush {:.0f}.", Longest[Phases], Longest[Perf26::Bots], Longest[Replication], Longest[Flush]);

			// About two minutes apart, and only when the server is too slow.
			if (Lines++ % 4 == 0 && Samples < 6 && PerFrame > 36)
			{
				++Samples;

				if (auto Thread = CreateThread(0, 0, Sample, 0, 0, 0))
					CloseHandle(Thread);
			}
		}

		for (auto& Part : Total)
			Part = 0;

		for (auto& Part : Longest)
			Part = 0;

		Worst = 0;
		Frames = 0;
		Listed = 0;
		WindowStart = Time;
	}
}
