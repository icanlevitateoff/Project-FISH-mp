#pragma once

// 26.x: what the match bots wear. The game has its own picker for them, but it comes back empty and they all wore the default
// skin. Taken from, in this order:
//  - The game's own list of bot skins with their weights, if this build still has it.
//  - Battle pass skins from season 2 up to the running season (FISH), half of them from the season before. A skin has to be loaded
//    to read where it's from, so that is done bit by bit in the lobby and kept in %TEMP%/FishMP/battlepass-skins-<version>.txt.
// -nobotskins turns it off.

#include "reboot.h"
#include "DataTable.h"
#include "fishbots.h"
#include "KismetStringLibrary.h"
#include "npcs26.h"
#include "SoftObjectPtr.h"
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace BotSkins26
{
	struct FSkin
	{
		std::string Name;
		int Season = 0;
		float Weight = 1.f;
	};

	inline std::vector<FSkin> Epic, BattlePass;
	inline std::vector<std::string> ToRead; // skins whose season isn't known yet, the next one last
	inline bool bStarted = false, bReady = false, bLookedForList = false;
	inline int Read = 0;
	inline ULONGLONG StartedAt = 0;

	inline std::filesystem::path GetCachePath()
	{
		std::error_code Error;
		return std::filesystem::temp_directory_path(Error) / "FishMP" / std::format("battlepass-skins-{:.2f}.txt", Fortnite_Version);
	}

	inline FName ToName(const std::string& Text)
	{
		std::wstring Wide(Text.begin(), Text.end());
		return UKismetStringLibrary::Conv_StringToName(Wide.c_str());
	}

	// A primary asset ID is two names, its type and its own. A name takes 8 bytes in ours, and 4 in some exes.
	inline int GetNameSize()
	{
		return AreNamesFourBytes() ? 4 : 8;
	}

	inline std::string ReadAssetName(const uint8* Id)
	{
		FName Name{};
		memcpy(&Name, Id + GetNameSize(), GetNameSize());
		return Name.ToString();
	}

	inline UObject* LoadSkin(const std::string& Name)
	{
		static FishBots::FnCall Call("/Script/Engine.KismetSystemLibrary.GetSoftObjectReferenceFromPrimaryAssetId");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		static FName Type = ToName("AthenaCharacter");
		int Result = Call.Offset("ReturnValue"), Id = Call.Offset("PrimaryAssetId");

		if (!Call.IsValid() || !Library || Result == -1 || Id == -1)
			return nullptr;

		auto AssetName = ToName(Name);
		Call.Reset();
		memcpy(Call.Params.data() + Id, &Type, GetNameSize());
		memcpy(Call.Params.data() + Id + GetNameSize(), &AssetName, GetNameSize());
		Call.Call(Library);
		return Npcs26::LoadReference(Call.Params.data() + Result);
	}

	// The season whose battle pass a skin is from, or 0.
	inline int GetBattlePassSeason(UObject* Skin)
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		static FLogBudget Budget{ 10 };
		int TagSize = TagStruct ? TagStruct->GetPropertiesSize() : 0, Offset = Skin->GetOffset("GameplayTags", false), Season = 0;

		if (Offset == -1 || TagSize < 4 || TagSize > (int)sizeof(FName))
			return 0;

		auto& Tags = Skin->Get<TArray<uint8>>(Offset); // a tag container starts with its tags
		std::string All;

		for (int i = 0; i < Tags.Num() && i < 32; ++i)
		{
			FName Tag{};
			memcpy(&Tag, (uint8*)Tags.Data + (size_t)i * TagSize, TagSize);
			auto Text = Tag.ToString();
			All += " " + Text;

			static const std::string Start = "Cosmetics.Source.Season";

			if (Text.starts_with(Start) && Text.find("BattlePass") != std::string::npos)
				Season = std::atoi(Text.c_str() + Start.size());
		}

		if (Budget.Take())
			LOG_INFO(LogBots, "Bot skins: tags of {}:{}.", Skin->GetName(), All);

		return Season;
	}

	// The game's own list: spawner component > libraries > table of skins with weights.
	inline void FindEpicList()
	{
		bLookedForList = true;

		static auto RowStruct = "/Script/FortniteGame.FortBotCosmeticItemDataTableRow";
		int IdOffset = FindOffsetStruct(RowStruct, "PrimaryAssetId", false), WeightOffset = FindOffsetStruct(RowStruct, "Weight", false);
		UObject* Component = nullptr;

		for (int i = 0; i < ChunkedObjects->Num() && !Component; ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (Object && Object->GetName() == "Default__BP_AISpawnerComp_Library_Phoebe_C")
				Component = Object;
		}

		int LibrariesOffset = Component ? Component->GetOffset("CosmeticLibraries", false) : -1;

		if (LibrariesOffset == -1 || IdOffset <= 0 || WeightOffset <= 0)
		{
			LOG_INFO(LogBots, "Bot skins: the game's own list isn't here (component {}, libraries 0x{:x}, id 0x{:x}, weight 0x{:x}).", Component != nullptr, LibrariesOffset, IdOffset, WeightOffset);
			return;
		}

		auto& Libraries = Component->Get<TArray<uint8>>(LibrariesOffset);
		LOG_INFO(LogBots, "Bot skins: the game's own picker has {} libraries.", Libraries.Num());

		for (int i = 0; i < Libraries.Num() && i < 8; ++i)
		{
			auto Library = Npcs26::LoadReference((uint8*)Libraries.Data + (size_t)i * GetSoftObjectSize());

			for (auto Property : { "CharactersDataTable", "FallbackCharactersDataTable" })
			{
				auto Table = (UDataTable*)(Library && Epic.empty() ? Npcs26::LoadProperty(Library, Property) : nullptr);
				LOG_INFO(LogBots, "Bot skins: {} of {}: {}.", Property, Library ? Library->GetName() : "nothing", Table ? ((UObject*)Table)->GetName() : "none");

				if (!Table)
					continue;

				for (auto& Pair : Table->GetRowMap<uint8>())
				{
					auto Row = Pair.Value();

					if (!Row)
						continue;

					FSkin Skin{ ReadAssetName(Row + IdOffset), 0, *(float*)(Row + WeightOffset) };

					if (Skin.Weight > 0.f && Skin.Name.size() > 4 && Skin.Name != "None")
						Epic.push_back(Skin);
				}
			}
		}

		std::string Some;

		for (size_t i = 0; i < Epic.size() && i < 60; ++i)
			Some += std::format(" {} ({:.2f})", Epic[i].Name, Epic[i].Weight);

		LOG_INFO(LogBots, "Bot skins: the game's own list has {} skins:{}.", Epic.size(), Some);
	}

	inline bool ReadCache()
	{
		std::ifstream File(GetCachePath());
		std::vector<FSkin> Found;
		std::string Season, Name;

		while (File >> Season >> Name)
		{
			if (Season == "end")
			{
				BattlePass = Found;
				return !Found.empty();
			}

			Found.push_back({ Name, std::atoi(Season.c_str()) });
		}

		return false;
	}

	inline void WriteCache()
	{
		std::error_code Error;
		std::filesystem::create_directories(GetCachePath().parent_path(), Error);
		std::ofstream File(GetCachePath());

		for (auto& Skin : BattlePass)
			File << Skin.Season << " " << Skin.Name << "\n";

		File << "end " << BattlePass.size() << "\n";
	}

	// The names of all skins, without loading them.
	inline void ListSkins()
	{
		static FishBots::FnCall Call("/Script/Engine.KismetSystemLibrary.GetPrimaryAssetIdList");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		int ListOffset = Call.Offset("OutPrimaryAssetIdList"), TypeOffset = Call.Offset("PrimaryAssetType");

		if (!Call.IsValid() || !Library || ListOffset == -1 || TypeOffset == -1)
		{
			LOG_WARN(LogBots, "Bot skins: this build can't list its skins.");
			return;
		}

		auto Type = ToName("AthenaCharacter");
		Call.Reset();
		memcpy(Call.Params.data() + TypeOffset, &Type, GetNameSize());
		Call.Call(Library);
		auto& Ids = *(TArray<uint8>*)(Call.Params.data() + ListOffset); // Num counts IDs, not bytes

		for (int i = 0; i < Ids.Num(); ++i)
		{
			auto Text = ReadAssetName((uint8*)Ids.Data + (size_t)i * GetNameSize() * 2);
			bool bOut = false;

			for (auto Part : { "NPC", "VIP", "TBD", "CINE", "Test", "Default" })
				bOut |= Text.find(Part) != std::string::npos;

			if (!bOut && Text.size() > 4)
				ToRead.push_back(Text);
		}

		LOG_INFO(LogBots, "Bot skins: {} skins in this build, {} to look at.", Ids.Num(), ToRead.size());
		Ids.FreeEngine();

		// Newer ones first (they are read from the back): last season's are wanted most.
		std::stable_sort(ToRead.begin(), ToRead.end(), [](const std::string& A, const std::string& B)
		{
			auto Rank = [](const std::string& Name) { return Name.starts_with("Character_") ? 2 : Name.starts_with("CID_A_") ? 1 : 0; };
			return Rank(A) < Rank(B);
		});
	}

	inline const FSkin* Pick()
	{
		int Newest = (int)Fortnite_Version;
		std::vector<const FSkin*> Choices;

		if (!Epic.empty())
		{
			for (auto& Skin : Epic)
				Choices.push_back(&Skin);
		}
		else
		{
			// Half from last season, some from this one, the rest from all older ones.
			float Roll = FishBots::RandomRange(0.f, 1.f);
			int Group = Roll < 0.5f ? 0 : Roll < 0.65f ? 1 : 2;

			auto Add = [&](int Wanted)
			{
				for (auto& Skin : BattlePass)
				{
					if (Skin.Season >= 2 && Skin.Season <= Newest && (Wanted == -1 || Wanted == (Skin.Season == Newest - 1 ? 0 : Skin.Season == Newest ? 1 : 2)))
						Choices.push_back(&Skin);
				}
			};

			Add(Group);

			if (Choices.empty())
				Add(-1);
		}

		float Total = 0.f;

		for (auto Skin : Choices)
			Total += Skin->Weight;

		float Left = FishBots::RandomRange(0.f, Total);

		for (auto Skin : Choices)
		{
			if ((Left -= Skin->Weight) <= 0.f)
				return Skin;
		}

		return Choices.empty() ? nullptr : Choices.back();
	}

	inline void Dress(FishBots::Bot* B)
	{
		static FLogBudget Budget{ 60 };

		for (int Try = 0; Try < 3; ++Try) // A skin can be listed and not be in the build.
		{
			auto Skin = Pick();
			auto Character = Skin ? LoadSkin(Skin->Name) : nullptr;

			if (!Character)
				continue;

			auto Hero = Npcs26::LoadProperty(Character, "HeroDefinition");
			std::string Seen;
			int Worn = 0;

			for (auto List : { "BaseCharacterParts", "CharacterParts" })
			{
				if (!Worn)
					Worn = Npcs26::WearList(B->Pawn, Character, List, Seen);
			}

			if (!Worn && Hero)
				Worn = Npcs26::WearParts(B->Pawn, Hero);

			if (Budget.Take())
				LOG_INFO(LogBots, "Bot skins: {} wears {} (season {}), {} parts.", FishBots::Stuck::BotName(B), Skin->Name, Skin->Season, Worn);

			if (!Worn)
				continue;

			int HeroOffset = Hero && B->PlayerState ? B->PlayerState->GetOffset("HeroType", false) : -1;

			if (HeroOffset != -1)
				B->PlayerState->Get<UObject*>(HeroOffset) = Hero;

			return;
		}
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nobotskins") != std::string::npos;

		if (bOff || !HasServerFixes() || !FishBots::bEnabled || !ChunkedObjects)
			return;

		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || GameState->GetGamePhase() < EAthenaGamePhase::Warmup)
			return;

		bool bLobby = GameState->GetGamePhase() == EAthenaGamePhase::Warmup;

		if (!bStarted)
		{
			bStarted = true;
			StartedAt = GetTickCount64();

			if (ReadCache())
				bReady = true;
			else
				ListSkins();

			LOG_INFO(LogBots, "Bot skins: {} battle pass skins known from an earlier run.", BattlePass.size());
		}

		// A few milliseconds a frame, and only in the lobby: loading would be felt in the match.
		auto Start = GetTickCount64();

		while (!bReady && Epic.empty() && bLobby && !ToRead.empty() && GetTickCount64() - Start < 4)
		{
			auto Name = ToRead.back();
			ToRead.pop_back();
			Read++;

			if (auto Skin = LoadSkin(Name))
			{
				if (int Season = GetBattlePassSeason(Skin); Season >= 2 && Season <= (int)Fortnite_Version)
					BattlePass.push_back({ Name, Season });
			}

			if (!ToRead.empty())
				continue;

			std::map<int, int> PerSeason;
			std::string Counts;

			for (auto& Known : BattlePass)
				PerSeason[Known.Season]++;

			for (auto& [Season, Count] : PerSeason)
				Counts += std::format(" {}:{}", Season, Count);

			LOG_INFO(LogBots, "Bot skins: looked at {} skins in {}s, {} from a battle pass (season:count{}).", Read, (GetTickCount64() - StartedAt) / 1000, BattlePass.size(), Counts);
			bReady = true;

			if (!BattlePass.empty())
				WriteCache();
		}

		// One bot a frame. In the lobby, wait until all skins are known; bots wear the default one until then.
		for (auto B : FishBots::AllBots)
		{
			if (!B->IsAlive() || !FishBots::HasLivePawn(B) || B->SkinPawnIndex == B->PawnIndex)
				continue;

			if (!bLookedForList) // Its class is loaded once there is a bot.
				FindEpicList();

			if ((!bReady && Epic.empty() && bLobby) || (Epic.empty() && BattlePass.empty()))
				return;

			B->SkinPawnIndex = B->PawnIndex;
			Dress(B);
			return;
		}
	}
}
