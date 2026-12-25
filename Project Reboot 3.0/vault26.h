#pragma once

// 26.30, server: whoever holds the keycard of a vault gets a marker on it. The game does this with its "indicated actors", which were
// left out of this exe. Map markers do work: each player's marker component has a list of them that goes to that player's game,
// which shows them like a ping. It only takes a position, so the vault may be far away and not loaded. (-novaultmarkers)

#include "reboot.h"
#include "conversation26.h"
#include "fishbots.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerStateAthena.h"
#include "GameplayStatics.h"
#include "NetSerialization.h"
#include "vehicles26.h"
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>

namespace Vault26
{
	struct FVault { const char *Card, *Name; double X, Y, Z; };

	// Read from the map's locks (BGA_Heist_Keycard_Lock_*) while they were loaded.
	constexpr FVault Vaults[] = {
		{ "templekeycard", "Temple", -236, -45268, -1900 },
		{ "slappyshoreskeycard", "Slappy Shores", 7968, 62208, 384 },
		{ "megacitykeycard", "Mega City", -50412, 28478, 385 },
		{ "estatekeycard", "Eclipsed Estate", 53532, -77760, 2700 },
		{ "hotelkeycard", "Sanguine Suites", 79614, 67392, 0 },
		{ "resortkeycard", "Relentless Retreat", -83176, -70852, -756 },
	};

	constexpr int VaultCount = sizeof(Vaults) / sizeof(Vaults[0]);
	constexpr int FirstId = 9000; // of our markers; the players' own count up from 0
	constexpr int Size = 0x168, ArrayAt = 0x108, OwnerAt = 0x18; // FFortWorldMarkerData and its list in 26.30
	constexpr uint8 LocationType = 1; // EFortWorldMarkerType, what a ping on the map is

	inline int FindVault(UFortItemDefinition* Definition)
	{
		static std::unordered_map<UObject*, int> Known;

		if (auto Found = Known.find(Definition); Found != Known.end())
			return Found->second;

		auto Name = Definition->GetName();
		int Result = -1;

		for (auto& Char : Name)
			Char = (char)std::tolower((unsigned char)Char);

		for (int i = 0; i < VaultCount && Name.starts_with("agid_"); ++i)
		{
			if (Name.find(Vaults[i].Card) != std::string::npos)
				Result = i;
		}

		if (Result == -1 && Name.find("keycard") != std::string::npos)
			LOG_INFO(LogDev, "Vault: no vault known for {}.", Definition->GetName());

		return Known[Definition] = Result;
	}

	// The list of markers that goes to this player.
	inline uint8* GetStream(AFortPlayerControllerAthena* Controller)
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.AthenaMarkerComponent");
		static auto Struct = FindObject<UStruct>(L"/Script/FortniteGame.FortWorldMarkerData");
		auto Component = Class ? (UObject*)Controller->GetComponentByClass(Class) : nullptr;

		if (!Component || !Struct || Struct->GetPropertiesSize() != Size)
			return nullptr;

		static int Offset = Component->GetOffset("MarkerStream", false);
		static int MarkersOffset = FindOffsetStruct("/Script/FortniteGame.FortWorldMarkerContainer", "Markers", false);
		return Offset == -1 || MarkersOffset != ArrayAt ? nullptr : (uint8*)Component + Offset;
	}

	inline int FindMarker(TArray<uint8>& Markers, int Id)
	{
		for (int i = 0; i < Markers.Num(); ++i)
		{
			if (*(int*)(Markers.Data + (size_t)i * Size + 0x10) == Id)
				return i;
		}

		return -1;
	}

	inline bool Add(AFortPlayerControllerAthena* Controller, int Vault)
	{
		auto Stream = GetStream(Controller);
		auto State = Controller->GetPlayerStateAthena();

		if (!Stream || !State)
			return false;

		auto& Markers = *(TArray<uint8>*)(Stream + ArrayAt);

		if (FindMarker(Markers, FirstId + Vault) != -1)
			return true;

		uint8 Marker[Size]{};
		*(FFastArraySerializerItem*)Marker = FFastArraySerializerItem();
		*(int*)(Marker + 0xC) = State->GetPlayerID();
		*(int*)(Marker + 0x10) = FirstId + Vault;
		*(UObject**)(Marker + OwnerAt) = State;
		Marker[0x20] = LocationType;
		double Position[3] = { Vaults[Vault].X, Vaults[Vault].Y, Vaults[Vault].Z }, Normal[3] = { 0, 0, 1 };
		memcpy(Marker + 0x28, Position, sizeof(Position));
		memcpy(Marker + 0x58, Normal, sizeof(Normal));
		*(int*)(Marker + 0x7C) = *(int*)(Marker + 0x88) = *(int*)(Marker + 0xB8 + 0x20) = *(int*)(Marker + 0xB8 + 0x40) = *(int*)(Marker + 0xB8 + 0x60) = -1; // no object
		auto Text = Conversation26::GetText(L""); // an all-zero text crashes when it's sent
		memcpy(Marker + 0xB8 + 8, &Text, sizeof(Text));

		auto Data = (uint8*)FMemory::Realloc(Markers.Data, (size_t)(Markers.Num() + 1) * Size, 0);

		if (!Data)
			return false;

		memcpy(Data + (size_t)Markers.Num() * Size, Marker, Size);
		Markers.Data = Data;
		Markers.ArrayMax = ++Markers.ArrayNum;
		((FFastArraySerializer*)Stream)->MarkItemDirty((FFastArraySerializerItem*)(Data + (size_t)(Markers.Num() - 1) * Size));
		Controller->ForceNetUpdate();
		return true;
	}

	inline void Remove(AFortPlayerControllerAthena* Controller, int Vault)
	{
		auto Stream = GetStream(Controller);

		if (!Stream)
			return;

		auto& Markers = *(TArray<uint8>*)(Stream + ArrayAt);
		int Index = FindMarker(Markers, FirstId + Vault);

		if (Index == -1)
			return;

		auto Last = Markers.Data + (size_t)(Markers.Num() - 1) * Size, Gone = Markers.Data + (size_t)Index * Size;

		if (Gone != Last)
			memcpy(Gone, Last, Size);

		--Markers.ArrayNum;
		((FFastArraySerializer*)Stream)->MarkArrayDirty();
		Controller->ForceNetUpdate();
	}

	struct FShown { int Index, Serial; bool Shown[VaultCount]; bool bFailed; };

	inline void TickUnguarded()
	{
		static ULONGLONG Next = 0;
		static std::map<AFortPlayerControllerAthena*, FShown> Players;

		if (GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1000;
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());

		for (int i = 0; i < Controllers.Num(); ++i)
		{
			auto Controller = (AFortPlayerControllerAthena*)Controllers.at(i);
			auto Inventory = Controller ? Controller->GetWorldInventory() : nullptr;

			if (!Inventory)
				continue;

			int Serial = Vehicles26::GetSerial(Controller);
			auto& Player = Players[Controller];

			if (Player.Index != Controller->InternalIndex || Player.Serial != Serial)
				Player = { Controller->InternalIndex, Serial };

			bool Held[VaultCount]{};
			auto& Entries = Inventory->GetItemList().GetReplicatedEntries();

			for (int j = 0; j < Entries.Num() && Controller->GetPawn(); ++j)
			{
				auto Definition = Entries.AtPtr(j, FFortItemEntry::GetStructSize())->GetItemDefinition();

				if (int Vault = Definition ? FindVault(Definition) : -1; Vault != -1)
					Held[Vault] = true;
			}

			for (int j = 0; j < VaultCount; ++j)
			{
				if (Held[j] == Player.Shown[j] || Player.bFailed)
					continue;

				if (!Held[j])
				{
					Remove(Controller, j);
				}
				else if (!Add(Controller, j))
				{
					Player.bFailed = true;
					LOG_WARN(LogDev, "Vault: couldn't mark {} for {}.", Vaults[j].Name, Controller->GetName());
					continue;
				}

				Player.Shown[j] = Held[j];
				LOG_INFO(LogDev, "Vault: {} {} the keycard of {}, marker {}.", Controller->GetName(), Held[j] ? "has" : "no longer has", Vaults[j].Name, Held[j] ? "sent" : "removed");
			}
		}

		Controllers.Free();
	}

	inline void Tick()
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001 || std::string(GetCommandLineA()).find("-novaultmarkers") != std::string::npos;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Vault: caught a crash at exe+0x{:x}, so there are no markers this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
