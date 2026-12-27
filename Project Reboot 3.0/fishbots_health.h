#pragma once

// 22.40 and up: a player who watches a bot sees 1 health, because the bots' health never arrives on the client (it logged 0).
// So the server tells players who are out of the match the bots' health itself, as a console message that our client DLL
// catches (SelfTest::OnClientMessage) and fills in.
//
// Message: "FishMPHealth", then for each bot "\nname\thealth\tshield". Only bots whose numbers changed.

#include "fishbots.h"
#include <map>

namespace FishBots
{
	inline void TickSpectatorHealth(EAthenaGamePhase Phase, float Time)
	{
		static float NextTime = 0.f;
		static std::map<int, std::map<std::string, std::pair<int, int>>> Sent; // By the controller's object array slot.

		if (!HasServerFixes() || Phase < EAthenaGamePhase::Aircraft)
		{
			Sent.clear();
			return;
		}

		if (Time < NextTime && NextTime < Time + 5.f)
			return;

		NextTime = Time + 0.5f;

		static FnCall Message("/Script/Engine.PlayerController.ClientMessage");
		static int InAircraftOffset = -2;

		if (!Message.IsValid())
			return;

		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto PC = (AFortPlayerControllerAthena*)Controllers.at(i);
			auto PlayerState = PC ? Cast<AFortPlayerStateAthena>(PC->GetPlayerState()) : nullptr;

			if (!PlayerState)
				continue;

			if (InAircraftOffset == -2)
				InAircraftOffset = PlayerState->GetOffset("bInAircraft", false);

			bool bOnBus = InAircraftOffset != -1 && PlayerState->ReadBitfieldValue(InAircraftOffset, GetFieldMask(PlayerState->GetProperty("bInAircraft", false)));

			if (PC->GetPawn() || bOnBus)
			{
				Sent.erase(PC->InternalIndex);
				continue;
			}

			auto& Known = Sent[PC->InternalIndex];
			std::string Text = "FishMPHealth";
			int Count = 0;

			for (auto B : AllBots)
			{
				if (!B->IsAlive() || !B->Pawn || !B->PlayerState || B->State == EBotState::InBus || !HasLivePawn(B))
					continue;

				std::pair<int, int> Numbers{ (int)std::ceil(B->Pawn->GetHealth()), (int)std::ceil(B->Pawn->GetShield()) };
				auto Name = B->PlayerState->GetPlayerName().ToString();
				auto Old = Known.find(Name);

				if (Name.empty() || (Old != Known.end() && Old->second == Numbers) || Count >= 25)
					continue;

				Known[Name] = Numbers;
				Count++;
				Text += "\n" + Name + "\t" + std::to_string(Numbers.first) + "\t" + std::to_string(Numbers.second);
			}

			if (Count == 0)
				continue;

			std::wstring Wide(Text.begin(), Text.end()); // Stays alive during the call; FString doesn't copy it.
			FString String(Wide.c_str());
			Message.Reset().Set("S", String).Set("MsgLifeTime", 1.f).Call(PC);

			static int Logged = 0;

			if (Logged++ < 5)
				LOG_INFO(LogBots, "FishBots: sent the health of {} bots to a spectator.", Count);
		}

		Controllers.Free();
	}
}
