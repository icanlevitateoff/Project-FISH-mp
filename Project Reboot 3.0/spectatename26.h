#pragma once

// Client, 22.40 and up: the name on the screen of a player who watches someone after dying. The game writes it once, each time the
// camera switches, and leaves it empty unless this client's own player controller is in the state "Spectating". Ours most
// likely isn't, because the server only sets that state on its own side. The watched player's state does have the right name (seen in the
// 25.30 log of 27 December), so when the text is empty or still someone else's, this writes the name into it.

#include "selftest.h"
#include "KismetTextLibrary.h"

namespace SpectateName26
{
	inline UObject* GetWatchedPawn()
	{
		auto PC = SelfTest::GetLocalPC();
		SelfTest::Params ViewTarget("/Script/Engine.Controller.GetViewTarget");
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawnAthena");
		auto Target = PC && PawnClass && ViewTarget.Call(PC) ? ViewTarget.Get<UObject*>("ReturnValue", nullptr) : nullptr;
		return SelfTest::IsLive(Target) && Target != SelfTest::GetLocalPawn() && Target->IsA(PawnClass) ? Target : nullptr;
	}

	// What the game itself would write there; empty is the bug.
	inline std::string GetGameName(UObject* PC)
	{
		auto Function = PC ? PC->FindFunction("GetSpectatingPlayerName") : nullptr;

		if (!Function)
			return "?";

		SelfTest::Params Name(Function->GetPathName());
		return Name.Call(PC) ? Name.Get<FString>("ReturnValue").ToString() : "?";
	}

	// The name texts of all "you were eliminated" screens in memory, by their place in the object list. Slow: reads the whole list.
	inline std::vector<std::pair<int, UObject*>> FindTexts()
	{
		static UClass* OverlayClass = nullptr;
		static auto ClassClass = FindObject<UClass>(L"/Script/CoreUObject.Class");
		std::vector<std::pair<int, UObject*>> Texts;

		for (int i = 0; ChunkedObjects && !OverlayClass && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (Object && Object->ClassPrivate == ClassClass && Object->GetName() == "EliminatedOverlay")
				OverlayClass = (UClass*)Object;
		}

		for (int i = 0; ChunkedObjects && OverlayClass && i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object || !Object->ClassPrivate || !Object->IsA(OverlayClass))
				continue;

			if (auto Text = SelfTest::GetObjectProp(Object, "Text_SpectatorName"))
				Texts.push_back({ Text->InternalIndex, Text });
		}

		static bool bLogged = false;

		if (!bLogged || !Texts.empty())
			LOG_INFO(LogInit, "[SpectateName] screen class {}, {} name texts.", OverlayClass ? "found" : "NOT found", Texts.size());

		bLogged = true;
		return Texts;
	}

	inline void TickLocal()
	{
		static ULONGLONG NextCheck = 0, NextSearch = 0;
		static std::vector<std::pair<int, UObject*>> Texts;
		static std::string LastName;
		static int Searches = 0, Logged = 0;
		auto Now = GetTickCount64();

		if (!HasServerFixes() || Now < NextCheck)
			return;

		NextCheck = Now + 200;

		auto Pawn = GetWatchedPawn();

		if (!Pawn)
		{
			Texts.clear();
			LastName.clear();
			Searches = 0;
			NextSearch = 0;
			return;
		}

		auto PlayerState = SelfTest::GetObjectProp(Pawn, "PlayerState");
		SelfTest::Params GetName("/Script/Engine.PlayerState.GetPlayerName");

		// Gone once the watched player dies: keep the text until the camera moves on.
		if (!PlayerState || !GetName.Call(PlayerState))
			return;

		auto Wanted = GetName.Get<FString>("ReturnValue");
		auto Name = Wanted.ToString();

		if (Name.empty())
			return;

		bool bNew = Name != LastName;
		LastName = Name;

		std::erase_if(Texts, [](const auto& Text) { return GetObjectByIndex(Text.first) != Text.second; });

		// The screen may be made a little after the camera switches.
		if (Texts.empty() && Now >= NextSearch && Searches < 20)
		{
			Searches++;
			NextSearch = Now + 1500;
			Texts = FindTexts();
		}

		if (bNew && Logged < 60)
		{
			Logged++;
			LOG_INFO(LogInit, "[SpectateName] watching {}, the game's own name for the screen is '{}'.", Name, GetGameName(SelfTest::GetLocalPC()));
		}

		for (auto& [Index, Text] : Texts)
		{
			SelfTest::Params GetText("/Script/UMG.TextBlock.GetText"), SetText("/Script/UMG.TextBlock.SetText");
			static auto TextBlockClass = FindObject<UClass>(L"/Script/UMG.TextBlock");

			if (!TextBlockClass || !Text->IsA(TextBlockClass) || !GetText.Call(Text))
				continue;

			auto Shown = UKismetTextLibrary::Conv_TextToString(GetText.Get<FText>("ReturnValue"));
			auto Old = Shown.ToString();
			Shown.Data.FreeEngine();

			if (Old == Name)
				continue;

			bool bSet = SetText.Set("InText", UKismetTextLibrary::Conv_StringToText(Wanted)).Call(Text);

			if (Logged < 60)
			{
				Logged++;
				SelfTest::Params Visible("/Script/UMG.Widget.IsVisible");
				bool bVisible = Visible.Call(Text) && Visible.Get<bool>("ReturnValue", false);
				LOG_INFO(LogInit, "[SpectateName] {}: said '{}', {} '{}', visible {}.", Text->GetName(), Old, bSet ? "now" : "couldn't set", Name, bVisible);
			}
		}

		Wanted.Data.FreeEngine();
	}
}
