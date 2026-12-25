#pragma once

// 26.30, server: the bounties of the job boards. The game's own code for giving one out was left out of this exe, but the players' half
// is there: tell the hunter's game that an "urgent quest" started and it shows the target with the time and the distance. So pick
// the target, watch it and pay the reward here. The board's two other jobs are quests, which don't exist on our server. (-nobounties)

#include "reboot.h"
#include "conversation26.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerStateAthena.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace Bounty26
{
	// Our own numbers: the game reads its own from tables that can't be read here.
	constexpr int Reward = 150;
	constexpr float Seconds = 300.f;
	constexpr double Closest = 5000; // cm; nobody who is right there

	struct FTarget
	{
		AFortPawn* Pawn;
		int PawnIndex, PawnSerial;
		AFortPlayerStateAthena* State;
		FishBots::Bot* Bot; // null for a player
	};

	struct FHunt
	{
		AFortPlayerControllerAthena* Hunter;
		int HunterIndex, HunterSerial;
		AFortPlayerStateAthena* HunterState;
		FTarget Target;
		ULONGLONG Until;
		int Threat = -1;
	};

	inline std::vector<FHunt> Hunts;

	constexpr const char* PartPath = "/Script/FortniteGame.FortControllerComponent_TransientQuests";
	constexpr const wchar_t* EventTag = L"SpecialEvent.huntingplayer.isHunter";

	inline UObject* GetPart(AFortPlayerControllerAthena* Controller)
	{
		static auto Class = FindObject<UClass>(std::string(PartPath));
		return Class ? (UObject*)Controller->GetComponentByClass(Class) : nullptr;
	}

	// Calls one of the part's functions, which the player's game then runs.
	inline bool Tell(AFortPlayerControllerAthena* Controller, const std::string& Name, const std::vector<uint8>& Values)
	{
		auto Part = GetPart(Controller);
		auto Fn = Part ? FindObject<UFunction>(std::string(PartPath) + "." + Name) : nullptr;

		if (!Fn || ((UStruct*)Fn)->GetPropertiesSize() < (int)Values.size())
		{
			LOG_WARN(LogDev, "Bounty: can't call {} (part {}, function {}, {} bytes for {}).", Name, Part != nullptr, Fn != nullptr, Fn ? ((UStruct*)Fn)->GetPropertiesSize() : 0, Values.size());
			return false;
		}

		std::vector<uint8> Params(((UStruct*)Fn)->GetPropertiesSize() + 32, 0);
		memcpy(Params.data(), Values.data(), Values.size());
		Part->ProcessEvent(Fn, Params.data());
		return true;
	}

	inline bool ShowPanel(const FHunt& Hunt, const std::string& Name)
	{
		static const std::string Struct = "/Script/FortniteGame.UrgentQuestData";
		static auto Type = FindObject<UStruct>(Struct);
		static int TimeOffset = FindOffsetStruct(std::string(PartPath) + ".ClientBroadcastOnUrgentQuestStarted", "EventTimeRemaining", false);
		int Size = Type ? Type->GetPropertiesSize() : 0;

		if (Size < 0x100 || TimeOffset < Size)
		{
			LOG_WARN(LogDev, "Bounty: the panel's data isn't known ({} bytes, time at {}).", Size, TimeOffset);
			return false;
		}

		std::vector<uint8> Data(TimeOffset + sizeof(float), 0);
		auto At = [&](const char* Property) { return FindOffsetStruct(Struct, Property, false); };
		auto Set = [&](const char* Property, const auto& Value) {
			if (int Offset = At(Property); Offset != -1 && Offset + (int)sizeof(Value) <= Size)
				memcpy(Data.data() + Offset, &Value, sizeof(Value));
		};

		// An all-zero text isn't an empty one: sending it would crash.
		auto Empty = Conversation26::GetText(L"");

		for (auto Property : { "EventTitle", "EventSubtitle", "EventSubtitleSecondary", "EventDescription", "EventDescriptionGamepad", "EventDescriptionTouch", "QuestProgressTextFormat" })
			Set(Property, Empty);

		auto Wide = std::wstring(Name.begin(), Name.end());
		Set("EventTag", Conversation26::GetTag(EventTag));
		Set("TotalEventTime", Seconds);
		Set("EventTitle", Conversation26::GetText(L"BOUNTY"));
		Set("EventSubtitle", Conversation26::GetText(L"Eliminate " + Wide));
		Set("EventDescription", Conversation26::GetText(L"Eliminate " + Wide + L" for " + std::to_wstring(Reward) + L" bars"));

		for (auto Property : { "bDisplayHUDData", "bDisplayStartedEventUI", "bShowBountyPriceAndDistance", "bShowBountyThreatInformation", "bHideQuestProgressBar" })
			Set(Property, true);

		Set("DisplayPlayer", Hunt.Target.State);
		Set("AcceptingPlayer", Hunt.HunterState);
		*(float*)(Data.data() + TimeOffset) = Seconds;
		return Tell(Hunt.Hunter, "ClientBroadcastOnUrgentQuestStarted", Data);
	}

	inline void WriteDistance(const FHunt& Hunt, int Metres)
	{
		auto Part = GetPart(Hunt.Hunter);
		int Offset = Part ? Part->GetOffset("TrackedHunterBountyTargetDistance", false) : -1;

		if (Offset != -1 && Part->Get<int>(Offset) != Metres)
		{
			Part->Get<int>(Offset) = Metres;
			Hunt.Hunter->ForceNetUpdate();
		}
	}

	inline bool IsLive(const FTarget& Target)
	{
		auto Item = GetItemByIndex(Target.PawnIndex);

		if (!Item || Item->Object != Target.Pawn || Item->SerialNumber != Target.PawnSerial || Target.Pawn->IsActorBeingDestroyed())
			return false;

		if (Target.Bot)
			return std::find(FishBots::AllBots.begin(), FishBots::AllBots.end(), Target.Bot) != FishBots::AllBots.end() && Target.Bot->IsAlive() && Target.Bot->Pawn == Target.Pawn;

		static int Offset = Target.Pawn->GetOffset("bIsDying", false);
		return Offset == -1 || !Target.Pawn->ReadBitfieldValue(Offset, GetFieldMask(Target.Pawn->GetProperty("bIsDying", false)));
	}

	// Who did it, from the death info of the target's player state, or from the last hit on a bot.
	inline bool IsHuntersKill(const FHunt& Hunt)
	{
		auto& Target = Hunt.Target;

		if (Target.Bot && std::find(FishBots::AllBots.begin(), FishBots::AllBots.end(), Target.Bot) != FishBots::AllBots.end() && Target.Bot->LastHitState)
			return Target.Bot->LastHitState == Hunt.HunterState;

		static int InfoOffset = Target.State->GetOffset("DeathInfo", false);
		static int WhoOffset = FindOffsetStruct("/Script/FortniteGame.DeathInfo", "FinisherOrDowner", false);

		if (InfoOffset == -1 || WhoOffset == -1)
			return false;

		auto Address = (uint8*)Target.State + InfoOffset + WhoOffset;
		auto Who = MemberOffsets::DeathInfo::bIsWeakFinisherOrDowner ? (UObject*)((TWeakObjectPtr<UObject>*)Address)->Get() : *(UObject**)Address;
		return Who && (Who == Hunt.HunterState || Who == Hunt.Hunter || Who == Hunt.Hunter->GetPawn());
	}

	inline void Pay(AFortPlayerControllerAthena* Controller)
	{
		static auto Bars = FindObject<UFortItemDefinition>(L"/Game/Items/ResourcePickups/Athena_WadsItemData.Athena_WadsItemData");
		auto Inventory = Controller->GetWorldInventory();

		if (!Bars || !Inventory)
		{
			LOG_WARN(LogDev, "Bounty: couldn't pay.");
			return;
		}

		Inventory->AddItem(Bars, nullptr, Reward, 0, true);
		Inventory->Update();
	}

	inline void End(const FHunt& Hunt, bool bWon, const char* Why)
	{
		std::vector<uint8> Data(8, 0);
		auto Tag = Conversation26::GetTag(EventTag);
		memcpy(Data.data(), &Tag, sizeof(Tag));
		static int StateOffset = FindOffsetStruct(std::string(PartPath) + ".ClientBroadcastOnUrgentQuestEnded", "QuestState", false);

		if (StateOffset > 0 && StateOffset < (int)Data.size())
			Data[StateOffset] = bWon ? 2 : 0; // EFortQuestState: completed, inactive

		Tell(Hunt.Hunter, "ClientBroadcastOnUrgentQuestEnded", Data);
		WriteDistance(Hunt, 0);

		if (bWon)
			Pay(Hunt.Hunter);

		LOG_INFO(LogDev, "Bounty: over for {}, {}.", Hunt.Hunter->GetName(), Why);
	}

	inline FHunt* Find(AFortPlayerControllerAthena* Hunter)
	{
		for (auto& Hunt : Hunts)
		{
			if (Hunt.Hunter == Hunter)
				return &Hunt;
		}

		return nullptr;
	}

	// One of the ten closest others that aren't right there.
	inline bool Choose(AFortPlayerControllerAthena* Hunter, FTarget& Result)
	{
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto Pawn = Hunter->GetPawn();
		auto State = Hunter->GetPlayerStateAthena();

		if (!GameMode || !Pawn || !State)
			return false;

		std::vector<std::pair<double, FTarget>> Others;
		auto Add = [&](AFortPawn* Other, AFortPlayerStateAthena* OtherState, FishBots::Bot* Bot) {
			if (!Other || !OtherState || Other == Pawn || OtherState->GetTeamIndex() == State->GetTeamIndex())
				return;

			FTarget Target{ Other, Other->InternalIndex, Vehicles26::GetSerial(Other), OtherState, Bot };

			if (IsLive(Target))
				Others.push_back({ Vehicles26::Distance(Other->GetActorLocation(), Pawn->GetActorLocation()), Target });
		};

		for (auto Bot : FishBots::AllBots)
		{
			if (Bot && Bot->IsAlive() && Bot->Pawn && FishBots::IsLive(Bot->Pawn, Bot->PawnIndex))
				Add(Bot->Pawn, Bot->PlayerState, Bot);
		}

		auto& Players = GameMode->GetAlivePlayers();

		for (int i = 0; i < Players.Num(); ++i)
		{
			if (auto Player = Players.at(i); Player && Player != Hunter)
				Add(Player->GetMyFortPawn(), Player->GetPlayerStateAthena(), nullptr);
		}

		if (Others.empty())
			return false;

		std::sort(Others.begin(), Others.end(), [](auto& A, auto& B) { return A.first < B.first; });
		auto Far = std::find_if(Others.begin(), Others.end(), [](auto& Other) { return Other.first >= Closest; });

		if (Far != Others.end())
			Others.erase(Others.begin(), Far);

		Result = Others[rand() % (std::min)(Others.size(), (size_t)10)].second;
		return true;
	}

	inline void Start(AFortPlayerControllerAthena* Hunter)
	{
		FTarget Target{};

		if (Find(Hunter) || !Choose(Hunter, Target))
		{
			LOG_INFO(LogDev, "Bounty: none for {}, {}.", Hunter->GetName(), Find(Hunter) ? "there's one already" : "nobody to hunt");
			return;
		}

		FHunt Hunt{ Hunter, Hunter->InternalIndex, Vehicles26::GetSerial(Hunter), Hunter->GetPlayerStateAthena(), Target, GetTickCount64() + (ULONGLONG)(Seconds * 1000.f) };
		auto Name = Target.State->GetPlayerName().ToString();
		bool bShown = ShowPanel(Hunt, Name);
		Hunts.push_back(Hunt);
		LOG_INFO(LogDev, "Bounty: {} hunts {} ({}), panel {}.", Hunter->GetName(), Name, Target.Bot ? "a bot" : "a player", bShown ? "sent" : "NOT sent");
	}

	// True if this was a job board and its menu showed.
	inline bool Use(AFortPlayerControllerAthena* Controller, AActor* Board)
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-nobounties") != std::string::npos;

		if (bOff || ((UObject*)Board->ClassPrivate)->GetName().find("StationProp_JobBoard") == std::string::npos)
			return false;

		static ULONGLONG LastUse = 0;
		static AFortPlayerControllerAthena* LastUser = nullptr;

		if (LastUser == Controller && GetTickCount64() - LastUse < 700) // one press can arrive more than once
			return true;

		LastUser = Controller;
		LastUse = GetTickCount64();

		// The nodes are those of the board's own conversation (Conversation_JobBoard).
		std::vector<Conversation26::FOption> Options;
		std::wstring Text = L"You are already hunting somebody.";

		if (!Find(Controller))
		{
			Text = L"Eliminate somebody nearby for " + std::to_wstring(Reward) + L" bars?";
			Options.push_back({ L"BOUNTY", L"Conversation.Choice.Category.Quest", { 0x487ecbadc4bd49a3, 0xf790f7167d0ee092 }, Start });
		}

		Options.push_back({ L"BACK", L"Conversation.Choice.Category.Back", { 0x44b0786ce623c406, 0xd1edde95e6fc64bc }, nullptr });
		return Conversation26::Show(Controller, Board, L"JOB BOARD", Text, { 0x4705decba2fa34fd, 0xe6cebff58ff7cbaf }, Options);
	}

	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0;
		auto Time = GetTickCount64();

		if (Hunts.empty() || Time < Next)
			return;

		Next = Time + 500;

		for (size_t i = Hunts.size(); i-- > 0;)
		{
			auto Item = GetItemByIndex(Hunts[i].HunterIndex);

			if (!Item || Item->Object != Hunts[i].Hunter || Item->SerialNumber != Hunts[i].HunterSerial) // left the match
			{
				Hunts.erase(Hunts.begin() + i);
				continue;
			}

			auto Hunt = Hunts[i];
			auto Pawn = Hunt.Hunter->GetPawn();
			const char* Why = nullptr;
			bool bWon = false;

			if (!IsLive(Hunt.Target))
			{
				bWon = IsHuntersKill(Hunt);
				Why = bWon ? "they got the target" : "somebody else or something else got the target";
			}
			else if (!Pawn)
				Why = "the hunter is out";
			else if (Time > Hunt.Until)
				Why = "the time is up";

			if (Why)
			{
				Hunts.erase(Hunts.begin() + i);
				End(Hunt, bWon, Why);
				continue;
			}

			double Metres = Vehicles26::Distance(Pawn->GetActorLocation(), Hunt.Target.Pawn->GetActorLocation()) / 100;
			WriteDistance(Hunt, (int)Metres);

			// A hunted player is warned, more so the closer the hunter is.
			int Threat = Metres < 75 ? 2 : Metres < 200 ? 1 : 0;

			if (Hunt.Target.Bot || Threat == Hunt.Threat)
				continue;

			Hunts[i].Threat = Threat;

			if (auto Hunted = Cast<AFortPlayerControllerAthena>(Hunt.Target.Pawn->GetController()))
				Tell(Hunted, "ClientBroadcastOnPlayerBountyThreatLevelUpdated", { (uint8)Threat });
		}
	}

	inline void Tick()
	{
		static bool bOff = false;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Bounty: caught a crash at exe+0x{:x}, so they're off this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
