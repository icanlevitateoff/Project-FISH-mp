#pragma once

// 26.30, server: hot spots, the named places in gold on the map with loot drones above them. The game's blueprint for them is there but
// never gets to choose any on our server, so ask it to, and have it change the names on the map. (-nohotspots turns it off.)

#include "reboot.h"
#include "fishbots.h"
#include "GameplayStatics.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace Golden26
{
	inline std::vector<std::string> Places; // tags of the ones shown in gold

	inline int GetTagSize()
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		int Size = TagStruct ? TagStruct->GetPropertiesSize() : 0;
		return Size >= 4 && Size <= (int)sizeof(FName) ? Size : 0;
	}

	inline std::vector<std::string> ReadTags(const void* Container) // it starts with its tags
	{
		std::vector<std::string> Result;
		auto& Tags = *(TArray<uint8>*)Container;
		int TagSize = GetTagSize();

		for (int i = 0; TagSize && Tags.Data && i < Tags.Num() && i < 32; ++i)
		{
			FName Tag{};
			memcpy(&Tag, Tags.Data + (size_t)i * TagSize, TagSize);
			Result.push_back(Tag.ToString());
		}

		return Result;
	}

	inline void Show(AFortGameStateAthena* GameState)
	{
		int TagSize = GetTagSize(), Offset = GameState->GetOffset("GoldenPoiLocationTags", false);

		if (Offset == -1 || !TagSize || !FMemory::Realloc)
			return;

		auto& Tags = GameState->Get<TArray<uint8>>(Offset); // a tag container starts with its tags
		Tags.Data = (uint8*)FMemory::Realloc(Tags.Data, Places.size() * TagSize, 0);
		Tags.ArrayNum = Tags.ArrayMax = (int)Places.size();

		for (size_t i = 0; i < Places.size(); ++i)
		{
			auto Tag = UKismetStringLibrary::Conv_StringToName(std::wstring(Places[i].begin(), Places[i].end()).c_str());
			memcpy(Tags.Data + i * TagSize, &Tag, TagSize);
		}

		GameState->ForceNetUpdate();
	}

	inline std::string Join(const std::vector<std::string>& Tags)
	{
		std::string Text;

		for (auto& Tag : Tags)
			Text += " " + Tag;

		return Text.empty() ? " none" : Text;
	}

	inline std::vector<std::string> ReadList(UObject* Manager, const char* Name)
	{
		int Offset = Manager->GetOffset(Name, false);
		return Offset != -1 ? ReadTags((uint8*)Manager + Offset) : std::vector<std::string>();
	}

	// Calls one of the manager's functions. First: what its first parameter starts with.
	inline bool Call(UObject* Manager, const char* Name, std::vector<uint8>& Params, const void* First = nullptr, size_t FirstSize = 0)
	{
		auto Fn = Manager->FindFunction(Name);

		if (!Fn)
			return false;

		Params.assign(((UStruct*)Fn)->GetPropertiesSize() + 64, 0);

		if (First && FirstSize <= Params.size())
			memcpy(Params.data(), First, FirstSize);

		Manager->ProcessEvent(Fn, Params.data());
		return true;
	}

	// The manager waits for word that the playlist is ready, which never comes here. So make it choose, as it would have then.
	inline void Choose(AFortGameStateAthena* GameState, AActor* Manager)
	{
		std::vector<uint8> Params;
		bool bAsked = Call(Manager, "IsEnabled", Params);
		LOG_INFO(LogDev, "Hot spots: enabled for this playlist: {}. Can be:{}. Text tags:{}.", bAsked ? Params[0] ? "yes" : "no" : "unknown", Join(ReadList(Manager, "PoiTags")),
			Join(ReadList(Manager, "POITextContextTags")));

		const char* How = "the game had chosen";

		if (ReadList(Manager, "GoldenPOITags").empty())
			How = Call(Manager, "PickSpawners", Params) ? "we asked the game to choose" : "couldn't ask the game";

		Places = ReadList(Manager, "GoldenPOITags");
		LOG_INFO(LogDev, "Hot spots: {}:{}.", How, Join(Places));

		if (Places.empty())
			return;

		// The names on the map, which is a part of the game state that players get.
		int Offset = Manager->GetOffset("GoldenPOITags", false);
		auto List = Manager->Get<TArray<uint8>>(Offset); // only lent to it
		bool bNames = Call(Manager, "SetMiniMapOverrideForSelectedPOIs", Params, &List, sizeof(List));
		Show(GameState);
		Manager->ForceNetUpdate();
		LOG_INFO(LogDev, "Hot spots: names on the map {}.", bNames ? "asked for" : "NOT changed, the function is missing");
	}

	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0, FoundAt = 0;
		static bool bDone = false;
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (bDone || Time < Next || !GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		Next = Time + 1000;
		auto Class = FindObject<UClass>(L"/GoldenPOI/Gameplay/B_GoldenPOI_Manager_V2.B_GoldenPOI_Manager_V2_C");

		static FLogBudget Budget{ 1 };

		if (!Class)
		{
			if (Budget.Take())
				LOG_INFO(LogDev, "Hot spots: the game's manager class isn't loaded.");

			return;
		}

		auto Managers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);
		auto Manager = Managers.Num() > 0 ? Managers.at(0) : nullptr;
		Managers.Free();

		if (!Manager)
		{
			if (Budget.Take())
				LOG_INFO(LogDev, "Hot spots: there's no manager on the map.");

			return;
		}

		if (!FoundAt)
			FoundAt = Time;

		if (Time - FoundAt < 5000) // it may still do it by itself
			return;

		bDone = true;
		Choose(GameState, Manager);
	}

	inline void Tick()
	{
		static bool bOff = !RvaOnBuild(26.30, 1) && !RvaOnBuild(25.30, 1) || std::string(GetCommandLineA()).find("-nohotspots") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Hot spots: caught a crash at exe+0x{:x}, so they're off this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
