#pragma once

// Tells the backend on this computer whether players can join, so that Play in the lobby waits for a server that's
// still loading or in the middle of a match. LawinServer reads it (src/matchmaker/gameserver.js). Works on every build.
// Also ends a 26.30 match that everyone has left. (-keepmatch lets it go on.)

#include <Windows.h>
#include <winhttp.h>
#include <atomic>
#include <string>
#include "reboot.h"
#include "globals.h"
#include "gameport.h"
#include "FortGameStateAthena.h"
#include "NetDriver.h"
#include "joins26.h"
#include "testmode.h"
#include "victory26.h"

#pragma comment(lib, "winhttp.lib")

namespace MatchState
{
	enum EState { Loading, Open, Closed };

	constexpr ULONGLONG LeaveTime = 10000;

	inline std::atomic<int> State = Loading;

	inline bool Send(HINTERNET Connection, int Value)
	{
		static const char* Names[] = { "loading", "open", "closed" };
		std::string Body = std::string("{\"state\":\"") + Names[Value] + "\",\"port\":" + std::to_string(GetGamePort()) + "}";
		bool bSent = false;

		if (auto Request = WinHttpOpenRequest(Connection, L"POST", L"/fishmp/api/gameserver/state", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0))
		{
			DWORD Status = 0, Size = sizeof(Status);
			bSent = WinHttpSendRequest(Request, L"Content-Type: application/json", (DWORD)-1, Body.data(), (DWORD)Body.size(), (DWORD)Body.size(), 0)
				&& WinHttpReceiveResponse(Request, nullptr)
				&& WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &Status, &Size, WINHTTP_NO_HEADER_INDEX)
				&& Status == 204;
			WinHttpCloseHandle(Request);
		}

		return bSent;
	}

	// From its own thread, so that a slow backend never holds up the game.
	inline DWORD WINAPI Report(LPVOID)
	{
		auto Session = WinHttpOpen(L"FishMP", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);

		if (!Session)
			return 0;

		WinHttpSetTimeouts(Session, 2000, 2000, 2000, 2000);
		auto Connection = WinHttpConnect(Session, L"127.0.0.1", 3551, 0);
		int LastState = -1, LastResult = -1;
		ULONGLONG LastTime = 0;

		while (Connection)
		{
			int Value = State;

			if (Value != LastState || GetTickCount64() - LastTime >= 3000)
			{
				LastState = Value;
				LastTime = GetTickCount64();
				int Result = Send(Connection, Value);

				if (Result != LastResult)
				{
					LastResult = Result;
					LOG_INFO(LogDev, "MatchState: the backend {}.", Result ? "gets our state" : "doesn't take our state (older or on another computer?)");
				}
			}

			Sleep(250);
		}

		return 0;
	}

	inline void Start()
	{
		CreateThread(0, 0, Report, 0, 0, 0);
	}

	// Nobody can come back once the bus has left, so a match without players would only keep the next one waiting.
	inline void EndLeftMatch(UNetDriver* NetDriver)
	{
		static const bool bKeep = std::string(GetCommandLineA()).find("-keepmatch") != std::string::npos;
		static ULONGLONG EmptySince = 0;
		static bool bTold = false;

		if (bKeep || bTold || Victory26::bEnded)
			return;

		if (NetDriver->GetClientConnections().Num() > 0)
		{
			EmptySince = 0;
			return;
		}

		if (!EmptySince)
			EmptySince = GetTickCount64();

		if (GetTickCount64() - EmptySince < LeaveTime)
			return;

		bTold = true;
		LOG_INFO(LogDev, "MatchState: every player has left, so this match is over.");
		LOG_INFO(LogDev, "TeamsLeft: 1"); // The launcher restarts the server on this exact line.
	}

	// Called by the server every tick.
	inline void Tick(UNetDriver* NetDriver)
	{
		if (!Globals::bStartedListening || TestMode::IsOn()) // Nobody should join a test.
		{
			State = Loading;
			return;
		}

		// Other builds let players in at any time.
		auto GameState = Joins26::bActive ? Cast<AFortGameStateAthena>(GetWorld()->GetGameState()) : nullptr;
		bool bStarted = GameState && GameState->GetGamePhase() >= EAthenaGamePhase::Aircraft;

		if (int New = bStarted ? Closed : Open; State != New)
		{
			State = New;
			LOG_INFO(LogDev, "MatchState: players {} join now.", New == Open ? "can" : "can't");
		}

		if (bStarted)
			EndLeftMatch(NetDriver);
	}
}
