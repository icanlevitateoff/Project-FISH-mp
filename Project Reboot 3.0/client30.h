#pragma once

// 28.00 and 30.00 (CL 33962396), in a player's game only. Everything below was seen on 30.00; 28.00 has the same functions, so it gets
// the same treatment, but hasn't been run yet. The game has a security check of its own that ends in "Corrupted data was found in
// game files, preventing online play" in the lobby, although the files are fine, and closes the game when that is confirmed. Its log
// says "LogAppES: Display: closing code 1:10". What sets it off isn't known: the check itself is scrambled, and 26.30 doesn't do it.
// FISH chose to hide it (30 December 2026). This doesn't touch EasyAntiCheat, which isn't running here, and no file is changed.

#include <Windows.h>
#include <intrin.h>

#include "finder.h"
#include "hooking.h"

namespace Client30
{
	// The exe's last section, without a name, holds that check's code.
	inline bool IsInCheck(uint64 Rva) { return Is2800() ? Rva >= 0x1270A000 && Rva < 0x12998200 : Rva >= 0x141C9000 && Rva < 0x14469600; }

	// Shows the message (this, its text, a switch). The game only waits for its button, so nothing misses it.
	inline void ShowSecurityMessageHook(void* Object, void* Text, bool bSwitch)
	{
		static int Logged = 0;

		if (Logged++ < 10)
			LOG_INFO(LogInit, "[Client30] Hid the game's security message.");
	}

	inline void (*RequestExitOriginal)(bool bForce, unsigned char Status, const wchar_t* CallSite) = nullptr;

	// The same check asks the game to quit when a player controller goes away, which joining a match does too (seen on the server).
	// Only that caller is ignored: the Quit button, closing the window and everything else still close the game.
	inline void RequestExitHook(bool bForce, unsigned char Status, const wchar_t* CallSite)
	{
		auto Caller = (uint64)_ReturnAddress() - (uint64)GetModuleHandleW(0);

		if (IsInCheck(Caller))
		{
			LOG_INFO(LogInit, "[Client30] Ignored the security check's quit (from 0x{:x}).", Caller);
			return;
		}

		LOG_INFO(LogInit, "[Client30] The game is closing (from 0x{:x}).", Caller);
		return RequestExitOriginal(bForce, Status, CallSite);
	}

	// A server and a player must use the same replication system. The game's config turns the new one (Iris) on, but a server started
	// with -nomcp always uses the old one, so joining failed with "Server is incompatible with the local version of the game". The game
	// reads this number (net.Iris.UseIrisReplication) for each connection. Called often, in case a config sets it again.
	inline void KeepIrisOff()
	{
		static auto UseIris = (int*)(RvaOnBuild(28.00, 0x11286A68) | RvaOnBuild(30.00, 0x12BF67B0));

		if (!UseIris || *UseIris == 0)
			return;

		LOG_INFO(LogInit, "[Client30] Turned the new replication system off (it was {}).", *UseIris);
		*UseIris = 0;
	}

	// The Match Quests panel opens by itself before the match. Our server has no quests to offer, so it's empty, and on 28.00 the
	// pickaxe can't swing while it's open (FISH, 30 December 2026). This is the game's own setting for it,
	// Athena.MatchQuests.OpenByDefault. Its key still opens the panel. Set once, so a player can turn it back on in the console.
	inline void KeepMatchQuestsClosed()
	{
		static auto Setting = (bool**)(RvaOnBuild(28.00, 0x113D4CB0) | RvaOnBuild(30.00, 0x12D495F8));
		static bool bDone = false;

		if (bDone || !Setting || !*Setting)
			return;

		bDone = true;
		auto Values = *Setting; // the game thread's copy and the render thread's
		LOG_INFO(LogInit, "[Client30] The Match Quests panel no longer opens by itself (it was {}).", (int)Values[0]);
		Values[0] = Values[1] = false;
	}

	// The check also closes the game with a timer that says nothing (seen 7 seconds after the bus started, 30 December 2026). The
	// timer runs this small function, which only asks the game to quit. Nothing else in the exe makes a timer with it.
	inline void SilentQuitTimerHook()
	{
		static int Logged = 0;

		if (Logged++ < 10)
			LOG_INFO(LogInit, "[Client30] Ignored the security check's quit timer.");
	}

	inline void Install()
	{
		auto ShowMessage = RvaOnBuild(28.00, 0x473C6E0) | RvaOnBuild(30.00, 0x4BE7EC0);
		auto RequestExit = RvaOnBuild(28.00, 0x3828CCC) | RvaOnBuild(30.00, 0x3C3641C); // FPlatformMisc::RequestExitWithStatus

		if (!ShowMessage || !RequestExit)
			return;

		auto Status = MH_Initialize();

		if (Status != MH_OK && Status != MH_ERROR_ALREADY_INITIALIZED)
		{
			LOG_WARN(LogInit, "[Client30] MinHook failed to start, the security message will show.");
			return;
		}

		bool bMessage = Hooking::MinHook::Hook((PVOID)ShowMessage, (PVOID)ShowSecurityMessageHook, nullptr, "ShowSecurityMessage");
		bool bExit = Hooking::MinHook::Hook((PVOID)RequestExit, (PVOID)RequestExitHook, (PVOID*)&RequestExitOriginal, "RequestExit");
		bool bTimer = Hooking::MinHook::Hook((PVOID)(RvaOnBuild(28.00, 0x8194FE0) | RvaOnBuild(30.00, 0x8C7FE20)), (PVOID)SilentQuitTimerHook, nullptr, "SilentQuitTimer");
		LOG_INFO(LogInit, "[Client30] Security message hook: {}, quit hook: {}, quit timer hook: {}.", bMessage, bExit, bTimer);
	}
}
