#pragma once

// 25.30 and 26.30: a kill feed message names players by account ID only. Our bots had none, and the game counts two empty IDs as the
// same player, so every bot in the feed became "Anonymous[number]". Each bot gets an ID of its own, of the joined player's
// type: the client can only read back an ID of a type whose online service it has loaded. The ID is most likely sent once,
// with the first copy of the player state, so it has to be there before that.

#include "OnlineReplStructs.h"

namespace FishBots::Ids
{
	// FUniqueNetIdRepl on 25.30 and 26.30: +0x08 the ID object, +0x10 its reference count, +0x20 the bytes to send.
	inline bool IsValid(uint8* Id)
	{
		auto Object = *(void***)(Id + 0x8);
		return Object && ((bool(__fastcall*)(void*))(*(void***)Object)[0x28 / 8])(Object);
	}

	inline FName PlayerType; // Kept for the next match, the type stays the same.
	inline bool bHasType = false, bFailed = false;

	inline bool FindPlayerType()
	{
		auto NetDriver = GetWorld()->GetNetDriver();

		if (bHasType || !NetDriver)
			return bHasType;

		auto& Connections = NetDriver->GetClientConnections();

		for (int i = 0; i < Connections.Num() && !bHasType; ++i)
		{
			auto PC = Connections.at(i) ? Cast<AFortPlayerControllerAthena>(Connections.at(i)->GetPlayerController()) : nullptr;
			auto State = PC ? PC->GetPlayerState() : nullptr;

			if (!State)
				continue;

			static int UniqueIdOffset = State->GetOffset("UniqueId", false);
			auto Id = UniqueIdOffset != -1 ? (uint8*)State + UniqueIdOffset : nullptr;

			if (!Id || !IsValid(Id))
				continue;

			auto Object = *(void***)(Id + 0x8);
			uint64 Type[2]{}; // This build's FName is 4 bytes, ours is 8.
			((void*(__fastcall*)(void*, void*))(*(void***)Object)[0x10 / 8])(Object, Type);
			PlayerType = FName((uint32)Type[0]);
			bHasType = PlayerType.IsValid();

			if (bHasType)
				LOG_INFO(LogBots, "FishBots: bots get account IDs of the player's type, {}.", PlayerType.ToString());
		}

		return bHasType;
	}

	inline void GiveUnguarded(AActor* PlayerState)
	{
		static auto FromString = (void(__fastcall*)(void* Id, uint32 Type, const FString& Text))(RvaOnBuild(26.30, 0x1798EB8) | RvaOnBuild(25.30, 0x176BC50)); // One of the two is 0.
		static int UniqueIdOffset = PlayerState->GetOffset("UniqueId", false);
		static int BotUniqueIdOffset = PlayerState->GetOffset("BotUniqueId", false);

		if (!FromString || UniqueIdOffset == -1)
			return;

		auto Id = (uint8*)PlayerState + UniqueIdOffset;

		if (IsValid(Id))
			return;

		if (!FindPlayerType())
		{
			static bool bLogged = false;

			if (!bLogged)
				LOG_WARN(LogBots, "FishBots: no player with a valid account ID yet, so bots get none and show as Anonymous.");

			bLogged = true;
			return;
		}

		static uint32 Counter = 0;
		auto Text = std::format(L"f15b07{:010x}{:016x}", ++Counter, (uint64)GetTickCount64());
		FString String;
		String.Data.Data = Text.data(); // The game copies it.
		String.Data.ArrayNum = String.Data.ArrayMax = (int)Text.size() + 1;

		auto Make = [&](uint8* Target)
		{
			FromString(Target, PlayerType.ComparisonIndex.Value, String);
			((FUniqueNetIdRepl*)Target)->GetReplicationBytes().ArrayNum = 0; // Made again when it's sent.
			return IsValid(Target);
		};

		bool bHadBotId = BotUniqueIdOffset != -1 && IsValid((uint8*)PlayerState + BotUniqueIdOffset);
		bool bMade = Make(Id);
		bool bMadeBotId = BotUniqueIdOffset != -1 && Make((uint8*)PlayerState + BotUniqueIdOffset);

		static int Logged = 0;

		if (Logged++ < 3 || !bMade)
			LOG_INFO(LogBots, "FishBots: account ID for a bot: valid {}, bot ID valid {} (the game had set one: {}).", bMade, bMadeBotId, bHadBotId);

		// Don't log this for every bot, and don't ask again.
		bFailed = !bMade;
	}

	// The game's own bot code can turn on anonymous mode for a bot, and then clients show "Anonymous[number]" whatever its name
	// is. Checked every frame before anything is sent, so no client ever sees it on.
	inline void ShowName(AActor* PlayerState)
	{
		if (!HasServerFixes() || !PlayerState)
			return;

		static int Offset = PlayerState->GetOffset("bUsingAnonymousMode", false);
		static auto Mask = Offset != -1 ? GetFieldMask(PlayerState->GetProperty("bUsingAnonymousMode", false)) : (uint8_t)0;
		static int Checked = 0, TurnedOff = 0;

		if (Offset == -1 && std::abs(Fortnite_Version - 26.30) <= 0.001) // From the exe.
		{
			Offset = 0x1245;
			Mask = 0x4;
		}

		if (Checked++ == 0)
			LOG_INFO(LogBots, "FishBots: anonymous mode {} on this build (0x{:x}, mask 0x{:x}).", Offset != -1 ? "found" : "not found", Offset, (int)Mask);

		if (Offset == -1 || !PlayerState->ReadBitfieldValue(Offset, Mask))
			return;

		PlayerState->SetBitfieldValue(Offset, Mask, false);

		if (++TurnedOff <= 5 || TurnedOff % 50 == 0)
			LOG_INFO(LogBots, "FishBots: turned off anonymous mode for {} ({} times so far).", ((AFortPlayerStateAthena*)PlayerState)->GetPlayerName().ToString(), TurnedOff);
	}

	inline void Give(AActor* PlayerState)
	{
		ShowName(PlayerState);

		if (bFailed || !PlayerState)
			return;

		void* Address = nullptr;

		if (!RunGuarded([](void* State) { GiveUnguarded((AActor*)State); }, PlayerState, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogBots, "FishBots: caught a crash while making a bot's account ID at exe+0x{:x}, bots go without.",
				__int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
