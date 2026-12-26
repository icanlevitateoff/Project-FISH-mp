#pragma once

// 26.30, server: whoever holds the keycard of a vault gets a marker on it. The game does this with its "indicated actors", which were
// left out of this exe. Map markers do work: each player's marker component has a list of them that goes to that player's game,
// which shows them like a ping. It only takes a position, so the vault may be far away and not loaded. (-novaultmarkers)

#include "reboot.h"
#include "bytecodedump26.h"
#include "conversation26.h"
#include "fishbots.h"
#include "FortInventory.h"
#include "FortPlayerControllerAthena.h"
#include "FortPlayerStateAthena.h"
#include "GameplayStatics.h"
#include "NetSerialization.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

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

	// The door opens in the players' games only. On the server it stays shut, and everybody who walks in is put back outside (16:37 on
	// 26 December). So once a lock took its card, the server lets everybody through that door.
	struct FSwipe { AFortPlayerControllerAthena* Controller; int Vault; FVector Lock; ULONGLONG Time; };

	inline std::vector<FSwipe> Swipes;
	inline std::vector<FSwipe> Opened;

	// A player uses something.
	inline void OnUse(AFortPlayerControllerAthena* Controller, AActor* Actor)
	{
		static bool bSupported = std::abs(Fortnite_Version - 26.30) < 0.001;

		if (!bSupported || !Actor || !((UObject*)Actor->ClassPrivate)->GetName().contains("Keycard_Lock"))
			return;

		auto At = Actor->GetActorLocation();
		int Nearest = -1;
		double Best = 3000.0; // cm

		for (int i = 0; i < VaultCount; ++i)
		{
			double Distance = std::hypot((double)At.X - Vaults[i].X, (double)At.Y - Vaults[i].Y, (double)At.Z - Vaults[i].Z);

			if (Distance < Best)
			{
				Best = Distance;
				Nearest = i;
			}
		}

		LOG_INFO(LogDev, "Vault: {} uses {} of {}.", Controller->GetName(), Actor->GetName(), Nearest != -1 ? Vaults[Nearest].Name : "no vault we know");

		if (Nearest != -1)
			Swipes.push_back({ Controller, Nearest, At, GetTickCount64() });
	}

	// This player's card is gone. Was it the lock that took it?
	inline void OnCardGone(AFortPlayerControllerAthena* Controller, int Vault)
	{
		std::erase_if(Swipes, [&](const FSwipe& Swipe) {
			if (GetTickCount64() - Swipe.Time > 8000)
				return true;

			if (Swipe.Controller != Controller || Swipe.Vault != Vault)
				return false;

			Opened.push_back(Swipe);
			Opened.back().Time = GetTickCount64();
			return true;
		});
	}

	inline void OpenDoors()
	{
		constexpr double Reach = 2500.0; // cm from the lock to its door
		static auto BuildingClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingActor");
		static FishBots::FnCall IsOn("/Script/Engine.Actor.GetActorEnableCollision"), SetOn("/Script/Engine.Actor.SetActorEnableCollision");
		static std::vector<UClass*> DoorClasses;
		static FLogBudget Budget{ 30 };
		static size_t Looked = 0;

		if (Opened.empty() || !BuildingClass)
			return;

		// What kind of door it is, from the actors near the lock. Only once for each vault that opens.
		if (Looked < Opened.size() && GetTickCount64() - Opened[Looked].Time > 1000)
		{
			auto& Swipe = Opened[Looked++];
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BuildingClass);
			int Found = 0;

			for (int i = 0; i < All.Num(); ++i)
			{
				auto Actor = All.at(i);

				if (!Actor || Vehicles26::Distance(Actor->GetActorLocation(), Swipe.Lock) > Reach)
					continue;

				auto Name = ((UObject*)Actor->ClassPrivate)->GetName();

				if (!Name.contains("Vault") || !Name.contains("Door"))
					continue;

				++Found;
				BytecodeDump26::DumpClass(Actor, true);

				if (std::find(DoorClasses.begin(), DoorClasses.end(), Actor->ClassPrivate) == DoorClasses.end())
					DoorClasses.push_back(Actor->ClassPrivate);
			}

			All.Free();
			LOG_INFO(LogDev, "Vault: {} took its card, {} doors near the lock.", Vaults[Swipe.Vault].Name, Found);
		}

		// Again and again: the server unloads the map and loads it with a shut door.
		for (auto Class : DoorClasses)
		{
			auto Doors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Doors.Num(); ++i)
			{
				auto Door = Doors.at(i);

				if (!Door || Door->IsActorBeingDestroyed() || !IsOn.Reset().Call(Door) || !IsOn.Get<bool>("ReturnValue", false))
					continue;

				for (auto& Swipe : Opened)
				{
					if (Vehicles26::Distance(Door->GetActorLocation(), Swipe.Lock) > Reach)
						continue;

					SetOn.Reset().Set<bool>("bNewActorEnableCollision", false).Call(Door);

					if (Budget.Take())
						LOG_INFO(LogDev, "Vault: {} of {} lets everybody through now.", Door->GetName(), Vaults[Swipe.Vault].Name);

					break;
				}
			}

			Doors.Free();
		}
	}

	struct FShown { int Index, Serial; bool Shown[VaultCount], Held[VaultCount]; bool bFailed; };

	inline void TickUnguarded()
	{
		static bool bNoMarkers = std::string(GetCommandLineA()).find("-novaultmarkers") != std::string::npos;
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
				if (Player.Held[j] && !Held[j])
					OnCardGone(Controller, j);

				Player.Held[j] = Held[j];

				if (bNoMarkers || Held[j] == Player.Shown[j] || Player.bFailed)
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
		OpenDoors();
	}

	inline void Tick()
	{
		static bool bOff = std::abs(Fortnite_Version - 26.30) > 0.001;
		void* Address = nullptr;

		if (bOff)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Vault: caught a crash at exe+0x{:x}, so there are no markers this time and vault doors stay shut.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
