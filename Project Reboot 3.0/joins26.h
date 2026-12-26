#pragma once

// 26.30, server: nobody can join a match that has started. Whoever tries is told so. (-latejoin lets them in.)

#include "reboot.h"
#include "finder.h"
#include "FortGameStateAthena.h"
#include "hooking.h"
#include <cmath>
#include <string>

namespace Joins26
{
	inline bool bActive = false;

	inline FString* (__fastcall* ApproveLoginOriginal)(UObject* Session, FString* Result, const FString* Options) = nullptr;

	// AFortGameSession::ApproveLogin: the text it gives is why a player can't come in, none lets them.
	inline FString* __fastcall ApproveLoginHook(UObject* Session, FString* Result, const FString* Options)
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Aircraft)
			return ApproveLoginOriginal(Session, Result, Options);

		const std::wstring Text = L"This match has already started.";
		auto& Out = *(TArray<wchar_t>*)Result; // not set up yet, so nothing to free
		Out.ArrayNum = Out.ArrayMax = (int)Text.size() + 1;
		Out.Data = AllocUnreal<wchar_t>(sizeof(wchar_t) * Out.ArrayNum);
		memcpy(Out.Data, Text.c_str(), sizeof(wchar_t) * Out.ArrayNum);
		LOG_INFO(LogDev, "Joins: turned a player away, the match has started (phase {}).", (int)GameState->GetGamePhase());
		return Result;
	}

	inline void Install()
	{
		auto Address = RvaOnBuild(26.30, 0x85B4B68);

		if (!Address || std::string(GetCommandLineA()).find("-latejoin") != std::string::npos)
			return;

		Hooking::MinHook::Hook((PVOID)Address, (PVOID)ApproveLoginHook, (PVOID*)&ApproveLoginOriginal, "ApproveLogin");
		bActive = true;
		LOG_INFO(LogDev, "Joins: nobody gets in once the bus has left.");
	}
}
