#pragma once

// 26.30 (and 25.30 and 28.00, which have the same layouts): the menus of machines and characters. The functions that start and run a conversation on the server are empty in this exe,
// but the players' half is there: tell it that a conversation starts and what to show, and it sends back what was picked. So the
// server says those two things itself. (-nomenus turns this off.)

#include "reboot.h"
#include "menu26.h"
#include "KismetStringLibrary.h"
#include "KismetTextLibrary.h"
#include "Stack.h"
#include "fishbots.h"
#include "FortPlayerControllerAthena.h"
#include "hooking.h"
#include "vehicles26.h"
#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Conversation26
{
	using FNode = std::array<uint64, 2>; // the id of a node of the menu's own file

	struct FOption
	{
		std::wstring Text;
		std::wstring Tag; // what kind of choice it is
		FNode Node;
		std::function<void(AFortPlayerControllerAthena*)> Picked;
		std::string Item = {}; // path of an item, for its icon
	};

	struct FOpen
	{
		AFortPlayerControllerAthena* Controller;
		int ControllerIndex, ControllerSerial;
		AActor* Machine;
		int MachineIndex, MachineSerial;
		ULONGLONG Since;
		std::vector<FOption> Options;
	};

	inline std::vector<FOpen> Opened;
	inline bool bWorks = false; // an answer came back at least once
	inline bool bInstalled = false;

	constexpr const char* Path = "/Script/CommonConversationRuntime.ConversationParticipantComponent.";

#pragma pack(push, 1)
	// 26.30's layouts. Names are 4 bytes there.
	struct FEntry { AActor* Actor; uint32 Tag; uint32 Pad; };
	struct FList { void* Data; int Num, Max; };
	struct FPair { FList Name, Value; }; // two strings

	struct FPayload
	{
		uint32 Speaker, Pad;
		FText Name, Text;
		FList Metadata;
		FList Participants;
		FNode Node;
		FList Options;
	};

	struct FChoice
	{
		FText Text;
		FList Tags, ParentTags;
		uint8 Type, Pad[7];
		FNode Node;
		FList NodeParameters;
		FList ExtraData;
	};
#pragma pack(pop)

	static_assert(sizeof(FText) == 0x18);
	static_assert(sizeof(FEntry) == 0x10);
	static_assert(offsetof(FPayload, Participants) == 0x48 && offsetof(FPayload, Node) == 0x58 && offsetof(FPayload, Options) == 0x68 && sizeof(FPayload) == 0x78);
	static_assert(offsetof(FChoice, Type) == 0x38 && offsetof(FChoice, Node) == 0x40 && offsetof(FChoice, ExtraData) == 0x60 && sizeof(FChoice) == 0x70);

	inline uint32 GetTag(const wchar_t* Name)
	{
		return UKismetStringLibrary::Conv_StringToName(Name).ComparisonIndex.Value;
	}

	inline FText GetText(const std::wstring& Text)
	{
		return UKismetTextLibrary::Conv_StringToText(Text.c_str());
	}

	template <typename T>
	inline FList MakeList(const std::vector<T>& Items)
	{
		if (Items.empty())
			return {};

		auto Data = AllocUnreal<uint8>(sizeof(T) * Items.size()); // small, and the game may still hold on to it
		memcpy(Data, Items.data(), sizeof(T) * Items.size());
		return { Data, (int)Items.size(), (int)Items.size() };
	}

	inline FList MakeString(const std::wstring& Text)
	{
		return MakeList(std::vector<wchar_t>(Text.c_str(), Text.c_str() + Text.size() + 1));
	}

	inline FList GetParticipants(const FOpen& Open)
	{
		return MakeList(std::vector<FEntry>{ { Open.Controller, GetTag(L"Conversation.Participant.Player"), 0 }, { Open.Machine, GetTag(L"Conversation.Participant.NPC"), 0 } });
	}

	// Calls one of the component's functions, which all take one argument.
	template <typename T>
	inline bool Tell(AFortPlayerControllerAthena* Controller, const char* Function, const T& Argument)
	{
		auto Part = Menu26::GetPart(Controller);
		auto Fn = Part ? FindObject<UFunction>(std::string(Path) + Function) : nullptr;

		if (!Fn || ((UStruct*)Fn)->GetPropertiesSize() < (int)sizeof(T))
		{
			LOG_WARN(LogDev, "Menu: can't call {} (part {}, function {}, {} bytes for {}).", Function, Part != nullptr, Fn != nullptr, Fn ? ((UStruct*)Fn)->GetPropertiesSize() : 0, sizeof(T));
			return false;
		}

		std::vector<uint8> Params(((UStruct*)Fn)->GetPropertiesSize() + 32, 0);
		memcpy(Params.data(), &Argument, sizeof(T));
		Part->ProcessEvent(Fn, Params.data());
		return true;
	}

	inline FOpen* Find(AFortPlayerControllerAthena* Controller)
	{
		for (auto& Open : Opened)
		{
			if (Open.Controller == Controller)
				return &Open;
		}

		return nullptr;
	}

	inline void Close(AFortPlayerControllerAthena* Controller, const char* Why)
	{
		auto Open = Find(Controller);

		if (!Open)
			return;

		Tell(Controller, "ClientExitConversation", GetParticipants(*Open));
		Tell(Controller, "ClientUpdateConversations", 0);
		LOG_INFO(LogDev, "Menu: closed, {}.", Why);
		Opened.erase(Opened.begin() + (Open - Opened.data()));
	}

	// Shows a menu to a player. False when that isn't possible.
	inline bool Show(AFortPlayerControllerAthena* Controller, AActor* Machine, const std::wstring& Name, const std::wstring& Text, const FNode& Node, const std::vector<FOption>& Options)
	{
		if (!bInstalled || !Menu26::GetPart(Controller) || !Menu26::GetPart(Machine))
			return false;

		Close(Controller, "another one opens");
		FOpen Open{ Controller, Controller->InternalIndex, Vehicles26::GetSerial(Controller), Machine, Machine->InternalIndex, Vehicles26::GetSerial(Machine), GetTickCount64(), Options };
		std::vector<FChoice> Choices;

		for (auto& Option : Options)
		{
			FChoice Choice{};
			Choice.Text = GetText(Option.Text);
			Choice.Tags = MakeList(std::vector<uint32>{ GetTag(Option.Tag.c_str()) });
			Choice.Type = 1; // UserChoiceAvailable
			Choice.Node = Option.Node;

			// The game looks for an "item" in the choice's extra data (0x7E84F2C) and shows a plain icon without one.
			if (!Option.Item.empty())
				Choice.ExtraData = MakeList(std::vector<FPair>{ { MakeString(L"item"), MakeString(std::wstring(Option.Item.begin(), Option.Item.end())) } });

			Choices.push_back(Choice);
		}

		FPayload Payload{};
		Payload.Speaker = GetTag(L"Conversation.Participant.NPC");
		Payload.Name = GetText(Name);
		Payload.Text = GetText(Text);
		Payload.Participants = GetParticipants(Open);
		Payload.Node = Node;
		Payload.Options = MakeList(Choices);

		Tell(Controller, "ClientUpdateConversations", 1); // how many are going on

		if (!Tell(Controller, "ClientStartConversation", GetParticipants(Open)) || !Tell(Controller, "ClientUpdateConversation", Payload))
			return false;

		LOG_INFO(LogDev, "Menu: showed {} choices of {} to {}.", Options.size(), Machine->GetName(), Controller->GetName());
		Opened.push_back(Open);
		return true;
	}

	inline void (*ServerAdvanceConversationOriginal)(UObject* Context, FFrame* Stack, void* Result) = nullptr;

	// A player picked something. The request starts with the id of the choice's node.
	inline void ServerAdvanceConversationHook(UObject* Context, FFrame* Stack, void* Result)
	{
		auto Controller = Cast<AFortPlayerControllerAthena>(((UActorComponent*)Context)->GetOwner());
		auto Open = Controller ? Find(Controller) : nullptr;
		FNode Node{};

		if (Stack->Locals)
			memcpy(&Node, Stack->Locals, sizeof(Node));

		LOG_INFO(LogDev, "Menu: {} picked {:016x} {:016x}{}.", Controller ? Controller->GetName() : "nobody", Node[0], Node[1], Open ? "" : ", but has no menu open");
		bWorks = true;

		if (Open)
		{
			std::function<void(AFortPlayerControllerAthena*)> Picked;

			for (auto& Option : Open->Options)
			{
				if (Option.Node == Node)
					Picked = Option.Picked;
			}

			Close(Controller, "something was picked");

			if (Picked)
				Picked(Controller);
		}

		ServerAdvanceConversationOriginal(Context, Stack, Result);
	}

	inline void Install()
	{
		if (!HasLateFixes() && !Is2800() || std::string(GetCommandLineA()).find("-nomenus") != std::string::npos)
			return;

		auto Default = FindObject<UObject>("/Script/CommonConversationRuntime.Default__ConversationParticipantComponent");
		auto Fn = FindObject<UFunction>(std::string(Path) + "ServerAdvanceConversation");
		bInstalled = Default && Fn && Hooking::MinHook::Hook(Default, Fn, ServerAdvanceConversationHook, (PVOID*)&ServerAdvanceConversationOriginal, false, true);
		LOG_INFO(LogDev, "Menu: answers can {}be heard.", bInstalled ? "" : "NOT ");
	}

	// Closes the menu of whoever walks away.
	inline void Tick()
	{
		for (size_t i = Opened.size(); i-- > 0;)
		{
			auto& Open = Opened[i];
			auto Item = GetItemByIndex(Open.ControllerIndex), MachineItem = GetItemByIndex(Open.MachineIndex);

			if (!Item || Item->Object != Open.Controller || Item->SerialNumber != Open.ControllerSerial)
			{
				Opened.erase(Opened.begin() + i);
				continue;
			}

			bool bMachine = MachineItem && MachineItem->Object == Open.Machine && MachineItem->SerialNumber == Open.MachineSerial && !Open.Machine->IsActorBeingDestroyed();
			auto Pawn = Open.Controller->GetPawn();

			if (!bMachine)
			{
				Tell(Open.Controller, "ClientExitConversation", FList{});
				Tell(Open.Controller, "ClientUpdateConversations", 0);
				Opened.erase(Opened.begin() + i);
			}
			else if (!Pawn || Vehicles26::Distance(Pawn->GetActorLocation(), Open.Machine->GetActorLocation()) > 600)
				Close(Open.Controller, "the player left");
		}
	}
}
