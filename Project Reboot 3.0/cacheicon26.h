#pragma once

// 26.30: the icon of a combat cache on the map and the compass, in the colour of its loot. The game keeps a list of "special actors" in its
// game state and draws an icon for each on every player's map (the same list as in bossicons28.h, with this build's places). The cache's own
// component should put it there, and on our server it doesn't. Log lines start with "Cache icon:"; -nocacheicons turns it off.

#include "reboot.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "KismetStringLibrary.h"
#include "selftest.h"
#include "SoftObjectPtr.h"
#include <cstring>
#include <format>
#include <string>

namespace CacheIcon26
{
	// FSpecialActorSpawnData as the 26.30 exe uses it.
	constexpr int DataSize = 0x3D8, BrushSize = 0xC0;
	constexpr int Brushes[] = { 0x20, 0xF0, 0x1C0 }; // minimap, full map, compass; each with its size as two doubles behind it

	using InitFn = void* (*)(void* Data);
	using AddFn = int (*)(AActor* List, void* Data);
	using RemoveFn = void (*)(AActor* List, uint32 ID);

	inline InitFn InitData = nullptr;
	inline AddFn Add = nullptr;
	inline RemoveFn Remove = nullptr;

	template <typename T, size_t N>
	inline bool Find(T& Function, uint64 Rva, const uint8 (&Expected)[N])
	{
		auto Address = RvaOnBuild(26.30, Rva);

		if (!Address || memcmp((void*)Address, Expected, N))
			return false;

		Function = (T)Address;
		return true;
	}

	inline bool FindFunctions()
	{
		return Find(Add, 0x8261170, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70, 0x18, 0x48 })
			&& Find(Remove, 0x827A928, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83 })
			&& Find(InitData, 0x825E65C, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48 });
	}

	inline AActor* GetList(AActor* GameState)
	{
		static int Offset = GameState->GetOffset("SpecialActorData", false);

		if (Offset <= 0)
			return nullptr;

		auto& List = GameState->Get<AActor*>(Offset);

		if (!List)
		{
			static auto ListClass = FindObject<UClass>(L"/Script/FortniteGame.FortSpecialActorReplicationInfo");
			static int Tries = 0;

			if (!ListClass || ++Tries > 3)
				return nullptr;

			List = GetWorld()->SpawnActor<AActor>(ListClass, FVector(), FQuat(), FVector(1, 1, 1), CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
			LOG_INFO(LogDev, "Cache icon: the game had no list of special actors, {}.", List ? "so we made one" : "and we couldn't make one");
		}

		return List;
	}

	// The picture the game itself shows when a player marks the cache: a grey canister with a blue cap (FISH's screenshot, 2 January).
	inline UObject* GetMarkerPicture(AActor* Cache)
	{
		static auto TextureClass = FindObject<UClass>(L"/Script/Engine.Texture2D");
		static int IconOffset = FindOffsetStruct("/Script/FortniteGame.MarkedActorDisplayInfo", "Icon", false);
		int Offset = Cache->GetOffset("MarkerDisplay", false);

		if (!TextureClass || Offset <= 0 || IconOffset < 0)
		{
			LOG_WARN(LogDev, "Cache icon: {} has no marker to look at ({:x}, {:x}).", Cache->GetName(), Offset, IconOffset);
			return nullptr;
		}

		auto& Soft = Cache->Get<TSoftObjectPtr<UObject>>(Offset + IconOffset);
		auto Picture = Soft.Get(TextureClass, true);
		bool bGood = SelfTest::IsLive(Picture) && Picture->IsA(TextureClass);
		LOG_INFO(LogDev, "Cache icon: the marker of {} has the picture {}: {}.", Cache->GetName(), Soft.SoftObjectPtr.ObjectID.AssetPathName.ComparisonIndex.Value > 0 ? Soft.SoftObjectPtr.ObjectID.GetPathString() : "none",
			bGood ? Picture->GetPathName() : "can't be loaded");

		if (bGood)
			return Picture;

		// For finding it by name next time.
		static bool bListed = false;

		if (!bListed)
		{
			bListed = true;
			int Count = ChunkedObjects ? ChunkedObjects->Num() : 0;

			for (int i = 0, Found = 0; i < Count && Found < 40; ++i)
			{
				auto Object = GetObjectByIndex(i);

				if (!Object || !Object->IsA(TextureClass))
					continue;

				auto Name = Object->GetName();

				if (Name.find("Cache") == std::string::npos && Name.find("Canister") == std::string::npos && Name.find("MidMatch") == std::string::npos && Name.find("SupplyDrop") == std::string::npos)
					continue;

				++Found;
				LOG_INFO(LogDev, "Cache icon: a picture that might fit: {}", Object->GetPathName());
			}
		}

		return nullptr;
	}

	// Otherwise: the one of the cache's map component if it has any, or else the one it shows as a hologram.
	inline UObject* GetPicture(AActor* Cache)
	{
		static int ResourceOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "ResourceObject", false);
		UObject* Picture = nullptr;
		std::string Seen;

		auto Look = [&](UObject* Object, bool bObjects)
		{
			if (!SelfTest::IsLive(Object))
				return;

			for (auto Class = (UClass*)Object->ClassPrivate; Class; Class = (UClass*)Class->GetSuperStruct())
			{
				for (auto Field = *(void**)(__int64(Class) + Offsets::Children); Field; Field = GetNext(Field))
				{
					auto KindClass = *(FName**)(__int64(Field) + 8);
					auto Kind = KindClass ? KindClass->ToString() : "";
					auto Name = GetFNameOfProp(Field)->ToString();
					int Offset = *(int*)(__int64(Field) + Offsets::Offset_Internal);
					UObject* Found = nullptr;

					if (Offset <= 0)
						continue;

					if (!bObjects && Kind == "StructProperty" && Name.find("Brush") != std::string::npos && ResourceOffset > 0 && Offset + ResourceOffset + 8 <= ((UStruct*)Object->ClassPrivate)->GetPropertiesSize())
						Found = Object->Get<UObject*>(Offset + ResourceOffset);
					else if (Kind == "ObjectProperty" && (Name.find("Icon") != std::string::npos || Name.find("Image") != std::string::npos))
						Found = Object->Get<UObject*>(Offset);

					if (!SelfTest::IsLive(Found))
						continue;

					auto Type = ((UObject*)Found->ClassPrivate)->GetName();

					if (Type.find("Texture2D") == std::string::npos && Type.find("Material") == std::string::npos)
						continue;

					Seen += " " + Name + "=" + Found->GetPathName();

					if (!Picture)
						Picture = Found;
				}
			}
		};

		Look(SelfTest::GetObjectProp(Cache, "FortMiniMapComponent_Discoverable"), false);
		Look(Cache, true);
		LOG_INFO(LogDev, "Cache icon: pictures of {}:{}", Cache->GetName(), Seen.empty() ? " none" : Seen);
		return Picture;
	}

	struct FIcon
	{
		uint32 ID = 0;
		int Rarity = -1;
		bool bShown = false, bFailed = false;
		UObject* Picture = nullptr;
		bool bOwnColors = false; // the marker's picture has colours of its own
	};

	inline bool IsOff()
	{
		static bool bOff = !RvaOnBuild(26.30, 1) || std::string(GetCommandLineA()).find("-nocacheicons") != std::string::npos || !FindFunctions();
		return bOff;
	}

	inline void Hide(FIcon& Icon)
	{
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto List = Icon.bShown && GameState ? GetList(GameState) : nullptr;
		Icon.bShown = false;

		if (List)
			Remove(List, Icon.ID);
	}

	// Rarity: 2 rare, 3 epic, 4 legendary.
	inline void Show(FIcon& Icon, AActor* Cache, int Rarity)
	{
		if (IsOff() || Icon.bFailed || Icon.bShown && Icon.Rarity == Rarity)
			return;

		static int ResourceOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "ResourceObject", false), SizeOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "ImageSize", false);
		static int TintOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "TintColor", false), ColorOffset = FindOffsetStruct("/Script/SlateCore.SlateColor", "SpecifiedColor", false);
		static int Made = 0;
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto List = GameState ? GetList(GameState) : nullptr;

		if (!Icon.ID)
		{
			Icon.ID = UKismetStringLibrary::Conv_StringToName(std::format(L"FishCombatCache{}", ++Made).c_str()).ComparisonIndex.Value;
			Icon.Picture = GetMarkerPicture(Cache);
			Icon.bOwnColors = Icon.Picture != nullptr;

			if (!Icon.Picture)
				Icon.Picture = GetPicture(Cache);
		}

		if (!List || !Icon.Picture || ResourceOffset <= 0 || TintOffset < 0 || ColorOffset < 0)
		{
			Icon.bFailed = true;
			LOG_WARN(LogDev, "Cache icon: none for {}: list {}, picture {}, brush {:x} {:x} {:x}.", Cache->GetName(), List != nullptr, Icon.Picture != nullptr, ResourceOffset, TintOffset, ColorOffset);
			return;
		}

		Hide(Icon);
		alignas(16) uint8 Data[DataSize + 0x40]{};
		InitData(Data); // its lists are empty and no picture is loaded yet, so nothing has to be freed afterwards
		*(AActor**)Data = Cache;
		*(uint32*)(Data + 0x8) = Icon.ID;

		const float White[4] = { 1.f, 1.f, 1.f, 1.f }, Colors[3][4] = { { 0.05f, 0.35f, 1.f, 1.f }, { 0.5f, 0.1f, 1.f, 1.f }, { 1.f, 0.4f, 0.05f, 1.f } };
		auto& Color = Icon.bOwnColors ? White : Colors[Rarity <= 2 ? 0 : Rarity == 3 ? 1 : 2];

		for (int Brush : Brushes)
		{
			*(UObject**)(Data + Brush + ResourceOffset) = Icon.Picture;
			memcpy(Data + Brush + TintOffset + ColorOffset, Color, sizeof(Color));

			auto Size = (double*)(Data + Brush + BrushSize);

			if (Size[0] <= 0.0 || Size[1] <= 0.0)
				Size[0] = Size[1] = 32.0;
		}

		Data[0x290] = 1; // on the compass too
		Data[0x291] = 1; // with the distance
		Data[0x2B4] = 1; // and in the storm

		int Index = Add(List, Data);
		Icon.bShown = Index != -1;
		Icon.bFailed = Index == -1;
		Icon.Rarity = Rarity;
		LOG_INFO(LogDev, "Cache icon: {} is on the map (entry {}, rarity {}, {}).", Cache->GetName(), Index, Rarity, Icon.Picture->GetName());
	}
}
