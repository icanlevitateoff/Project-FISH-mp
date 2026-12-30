#pragma once

// 26.30: what the game's own characters (henchmen, bosses, named characters) need besides their inventory (npcloot26.h):
//  - Their skin. The spawner's data names it, but it's empty by the time the server dresses them, so they were grey silhouettes.
//    Put it on the way our bots get theirs. (-nonpcskins turns it off.)
//  - The AI director. Nothing makes it in this exe, and without it their perception does nothing: they see nobody and never
//    fight. (-noaidirector turns it off, and so does a server that stopped soon after the first of them came, for one run.)

#include "reboot.h"
#include "npckill26.h"
#include "animals26.h"
#include "bytecodedump26.h"
#include "finder.h"
#include "fishbots.h"
#include "FortPlayerPawn.h"
#include "livingworld26.h"
#include "vehicles26.h"
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace Npcs26
{
	struct FNew
	{
		APawn* Pawn;
		int Index, Serial;
		UObject* Data; // the spawner's component list
		int DataIndex, DataSerial;
		ULONGLONG At;
	};

	inline std::vector<FNew> New;
	inline bool bSkinsOff = false;
	inline ULONGLONG FirstAt = 0; // the first of them came with a director around
	inline AActor* Director = nullptr;

	// Any 8 bytes will do.
	inline UObject* AsObject(uint64 Value)
	{
		if (Value < 0x10000 || Value > 0x7FFFFFFFFFFF || Value % 8)
			return nullptr;

		uint8 Header[sizeof(UObject)];

		if (!Animals26::Read((void*)Value, Header, sizeof(Header)))
			return nullptr;

		int Index = ((UObject*)Header)->InternalIndex;
		auto Item = Index > 0 && Index < ChunkedObjects->Num() ? GetItemByIndex(Index) : nullptr;
		return Item && (uint64)Item->Object == Value ? (UObject*)Value : nullptr;
	}

	// A reference to an asset: a plain pointer, or a soft one, which is then loaded.
	inline UObject* LoadReference(const void* Place)
	{
		static auto ObjectClass = FindObject<UClass>(L"/Script/CoreUObject.Object");

		if (auto Object = AsObject(*(uint64*)Place))
			return Object;

		TSoftObjectPtr<UObject> Soft{};
		memcpy(&Soft, Place, Fortnite_Version < 26 ? 0x18 : 0x10); // without the text at its end, which nothing here has
		return Soft.Get(ObjectClass, true);
	}

	inline UObject* LoadProperty(UObject* Object, const char* Name)
	{
		int Offset = Object ? Object->GetOffset(Name, false) : -1;
		return Offset != -1 ? LoadReference((uint8*)Object + Offset) : nullptr;
	}

	// The part of the spawner's data that is about looks.
	inline UObject* FindCosmetics(UObject* Data)
	{
		for (UStruct* Class = Data->ClassPrivate; Class; Class = Class->GetSuperStruct())
		{
			for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
			{
				uint64 Value = 0;
				int Offset = *(int*)(__int64(Property) + Offsets::Offset_Internal);

				if (Offset < 0x28 || Offset % 8 || Offset + 8 > ((UStruct*)Data->ClassPrivate)->GetPropertiesSize())
					continue;

				Animals26::Read((uint8*)Data + Offset, &Value, 8);
				auto Object = AsObject(Value);

				if (Object && ((UObject*)Object->ClassPrivate)->GetName().find("osmetic") != std::string::npos)
					return Object;
			}
		}

		return nullptr;
	}

	inline UObject* GetCharacter(void* Loadout)
	{
		static int Offset = FindOffsetStruct("/Script/FortniteGame.FortAthenaLoadout", "Character", false);
		return Offset > 0 ? LoadReference((uint8*)Loadout + Offset) : nullptr;
	}

	inline UObject* GetCharacterOf(UObject* Object, const char* Loadout)
	{
		int Offset = Object ? Object->GetOffset(Loadout, false) : -1;
		return Offset != -1 ? GetCharacter((uint8*)Object + Offset) : nullptr;
	}

	// The pieces of a skin sit in a list of plain or soft references.
	inline int WearList(AFortPlayerPawn* Pawn, UObject* Holder, const char* Name, std::string& Seen)
	{
		int ListOffset = Holder ? Holder->GetOffset(Name, false) : -1, Worn = 0;

		if (ListOffset == -1)
			return 0;

		auto& List = Holder->Get<TArray<uint8>>(ListOffset);
		Seen += std::format(" {}@0x{:x}:{}", Name, ListOffset, List.Num());

		if (List.Num() <= 0 || List.Num() > 16 || !List.Data)
			return 0;

		uint64 First = 0;
		Animals26::Read(List.Data, &First, 8);
		size_t Size = AsObject(First) ? 8 : GetSoftObjectSize();

		for (int i = 0; i < List.Num(); ++i)
		{
			auto Part = LoadReference((uint8*)List.Data + i * Size);
			int TypeOffset = Part ? Part->GetOffset("CharacterPartType", false) : -1;

			if (TypeOffset == -1)
				continue;

			Pawn->ServerChoosePart((EFortCustomPartType)Part->Get<uint8>(TypeOffset), Part);
			Seen += " " + Part->GetName();
			++Worn;
		}

		return Worn;
	}

	inline int WearParts(AFortPlayerPawn* Pawn, UObject* Hero)
	{
		const size_t SoftSize = GetSoftObjectSize(); // 0x28 up to 25.30: with 0x20 only the first part was found, and bots had no body (22.40)
		int SpecializationsOffset = Hero->GetOffset("Specializations", false), Worn = 0;

		if (SpecializationsOffset == -1)
			return 0;

		auto& Specializations = Hero->Get<TArray<uint8>>(SpecializationsOffset);

		for (int i = 0; i < Specializations.Num() && i < 4; ++i)
		{
			auto Specialization = LoadReference((uint8*)Specializations.Data + i * SoftSize);
			int PartsOffset = Specialization ? Specialization->GetOffset("CharacterParts", false) : -1;

			if (PartsOffset == -1)
				continue;

			auto& Parts = Specialization->Get<TArray<uint8>>(PartsOffset);

			for (int j = 0; j < Parts.Num() && j < 10; ++j)
			{
				auto Part = LoadReference((uint8*)Parts.Data + j * SoftSize);
				int TypeOffset = Part ? Part->GetOffset("CharacterPartType", false) : -1;

				if (TypeOffset == -1)
					continue;

				Pawn->ServerChoosePart((EFortCustomPartType)Part->Get<uint8>(TypeOffset), Part);
				++Worn;
			}
		}

		return Worn;
	}

	inline void Dress(const FNew& Npc)
	{
		static FLogBudget Budget{ 30 };
		static auto PlayerPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawn");
		auto Item = GetItemByIndex(Npc.Index);

		if (!Item || Item->Object != Npc.Pawn || Item->SerialNumber != Npc.Serial || !PlayerPawnClass || !Npc.Pawn->IsA(PlayerPawnClass))
			return; // animals have a body of their own

		auto Pawn = (AFortPlayerPawn*)Npc.Pawn;
		auto State = (UObject*)Pawn->GetPlayerState();
		auto DataItem = GetItemByIndex(Npc.DataIndex);
		auto Data = DataItem && DataItem->Object == Npc.Data && DataItem->SerialNumber == Npc.DataSerial ? Npc.Data : nullptr;
		auto Cosmetics = Data ? FindCosmetics(Data) : nullptr;
		auto Customization = Cosmetics ? LoadProperty(Cosmetics, "CharacterCustomization") : nullptr;
		auto OnController = GetCharacterOf((UObject*)Pawn->GetController(), "CosmeticLoadoutBC"), OnPawn = GetCharacterOf(Pawn, "CosmeticLoadout");
		auto InData = GetCharacterOf(Customization, "CosmeticLoadout");
		int HeroOffset = State ? State->GetOffset("HeroType", false) : -1;
		auto Name = [](UObject* Object) { return Object ? Object->GetName() : std::string("none"); };

		if (!InData && Customization)
		{
			int Offset = Customization->GetOffset("WeightedLoadouts", false);
			auto List = Offset != -1 ? Customization->GetPtr<TArray<uint8>>(Offset) : nullptr;

			if (List && List->Num() > 0)
				InData = GetCharacter(List->Data); // an entry starts with its loadout
		}

		auto Character = OnController ? OnController : OnPawn ? OnPawn : InData;
		auto Hero = Character ? LoadProperty(Character, "HeroDefinition") : nullptr;
		std::string Seen;
		int Worn = 0;

		// Newer skins have their parts on the character item, older ones on the hero.
		for (auto List : { "BaseCharacterParts", "CharacterParts" })
		{
			if (!Worn)
				Worn = WearList(Pawn, Character, List, Seen);
		}

		if (!Worn && Hero)
			Worn = WearParts(Pawn, Hero);

		if (Budget.Take())
			LOG_INFO(LogDev, "Characters: skin of {}: controller {}, pawn {}, hero {}, spawner data {} > {} > {} > {}; {} > {} parts put on;{}.", Pawn->GetName(), Name(OnController), Name(OnPawn),
				HeroOffset != -1 ? Name(State->Get<UObject*>(HeroOffset)) : "?", Name(Data), Name(Cosmetics), Name(Customization), Name(InData), Name(Hero), Worn, Seen.empty() ? " no lists" : Seen);

		if (Hero && HeroOffset != -1)
			State->Get<UObject*>(HeroOffset) = Hero;

		NpcKill26::SetName(Pawn, Character);
	}

	inline std::wstring GetGuardPath()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::wstring(Temp) + L"FishMP";
		CreateDirectoryW(Folder.c_str(), nullptr);
		return Folder + L"\\aidirector-starting.txt";
	}

	// The game refuses to make things that only a real server has. Lets it make one of them.
	inline AActor* SpawnServerOnly(UClass* Class, AActor* Owner)
	{
		static const uint8 Expected[] = { 0x48, 0x8B, 0x4D, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x90, 0x08, 0x01, 0x00, 0x00, 0x84, 0xC0, 0x0F };
		auto Code = (uint8*)RvaOnBuild(26.30, 0x1328AA8);
		DWORD Old = 0;
		bool bOpen = Code && !memcmp(Code, Expected, sizeof(Expected)) && VirtualProtect(Code + 13, 2, PAGE_EXECUTE_READWRITE, &Old);

		if (bOpen)
			*(uint16*)(Code + 13) = 0x010C; // "test al, al" becomes "or al, 1"
		else
			LOG_WARN(LogDev, "Characters: the check for server only actors isn't where we expect it.");

		auto Made = GetWorld()->SpawnActor<AActor>(Class, FTransform{}, CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn, false, Owner));

		if (bOpen)
		{
			*(uint16*)(Code + 13) = 0xC084;
			VirtualProtect(Code + 13, 2, Old, &Old);
		}

		return Made;
	}

	inline void MakeDirector()
	{
		if (std::string(GetCommandLineA()).find("-noaidirector") != std::string::npos)
			return;

		if (GetFileAttributesW(GetGuardPath().c_str()) != INVALID_FILE_ATTRIBUTES)
		{
			DeleteFileW(GetGuardPath().c_str());
			LOG_WARN(LogDev, "Characters: the last server stopped soon after its first character, so this one has no AI director. The next one tries again.");
			return;
		}

		auto GameMode = (UObject*)GetWorld()->GetGameMode();
		int Offset = GameMode ? GameMode->GetOffset("AIDirector", false) : -1;
		auto Class = FishBots::NativeAI::FindScriptClass("AthenaAIDirector");

		if (Offset == -1 || !Class)
		{
			LOG_WARN(LogDev, "Characters: no AI director on this build (place {}, class {}).", Offset, Class != nullptr);
			return;
		}

		auto& Slot = GameMode->Get<AActor*>(Offset);

		if (!Slot)
			Slot = SpawnServerOnly((UClass*)Class, (AActor*)GameMode);

		Director = Slot;
		LOG_INFO(LogDev, "Characters: the AI director is {}.", Slot ? Slot->GetFullName() : "missing, it couldn't be made");
	}

	// Called when the game sets up a character or an animal.
	inline void Add(APawn* Pawn, UObject* Component)
	{
		auto Data = Component->GetOuter();

		if (Data)
			New.push_back({ Pawn, Pawn->InternalIndex, Vehicles26::GetSerial(Pawn), Data, Data->InternalIndex, Vehicles26::GetSerial((AActor*)Data), GetTickCount64() });

		if (Director && !FirstAt)
		{
			FirstAt = GetTickCount64();
			auto File = CreateFileW(GetGuardPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

			if (File != INVALID_HANDLE_VALUE)
				CloseHandle(File);
		}
	}

	inline void TickUnguarded()
	{
		static bool bMade = false, bCleared = false;
		auto Time = GetTickCount64();

		if (!LivingWorld26::bStarted)
			return;

		if (!bMade && !Is2800()) // before anybody joins
		{
			bMade = true;
			MakeDirector();
		}

		if (FirstAt && !bCleared && Time - FirstAt > 60000)
		{
			bCleared = true;
			DeleteFileW(GetGuardPath().c_str());
		}

		// The game dresses them right after they spawn, so wait for that.
		if (!New.empty() && Time - New.front().At > 700)
		{
			auto Npc = New.front();
			New.erase(New.begin());

			if (!bSkinsOff)
				Dress(Npc);
		}
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-nonpcskins") != std::string::npos, bFirst = true;

		if (!RvaOnBuild(26.30, 1) && !Is2800())
			return;

		if (bFirst)
		{
			bFirst = false;
			bSkinsOff = bOff;
		}

		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bSkinsOff = true;
			LOG_ERROR(LogDev, "Characters: caught a crash at exe+0x{:x} while dressing one, so there are no more skins this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
