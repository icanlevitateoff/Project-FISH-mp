#pragma once

// Where functions are in builds whose exe we have looked through by hand. The searches in finder.h were made for other builds: on
// a new one they miss, or find the wrong function, which crashes the server. What is listed here is used as it is, and only the
// rest is searched for. "RemoveInventoryItemFrom" is no address: it is where the inventory interface sits in the controller. 0 means that the build doesn't have the function (or that nobody found it), so there is no search either.

#include "inc.h"
#include <Windows.h>
#include <cmath>
#include <string_view>

namespace KnownAddresses
{
	struct FEntry
	{
		double Version;
		std::string_view Name;
		uint32 Rva;
	};

	inline constexpr FEntry List[] = {
		// 22.40
		{ 22.40, "ProcessEvent", 0xDF0B84 },
		{ 22.40, "StaticFindObject", 0x496F258 },
		{ 22.40, "StaticLoadObject", 0x1A04124 },
		{ 22.40, "Realloc", 0x8602078 },
		{ 22.40, "SpawnActor", 0x10FF944 },
		{ 22.40, "InitHost", 0x613B0E0 },
		{ 22.40, "InitListen", 0x613B60C },
		{ 22.40, "PauseBeaconRequests", 0x8048BBC }, // not 0xE673D4: that wiped the start of the beacon, which crashed the server at the next cleanup
		{ 22.40, "TickFlush", 0xD48620 },
		{ 22.40, "NoMCP", 0xE37CE8 },
		{ 22.40, "DispatchRequest", 0x1B3C3B8 },
		{ 22.40, "GetMaxTickRate", 0x123DAFC },
		{ 22.40, "GetNetMode", 0x11CB754 },
		{ 22.40, "KickPlayer", 0x803FE10 },
		{ 22.40, "PickTeam", 0x768FF98 },
		{ 22.40, "AddToAlivePlayers", 0x767AF18 },
		{ 22.40, "RemoveFromAlivePlayers", 0x7691B38 },
		{ 22.40, "StartAircraftPhase", 0x7697224 },
		{ 22.40, "EnterAircraft", 0x7A8BC88 },
		{ 22.40, "SetZoneToIndex", 0x7696CC0 },
		{ 22.40, "GetSquadIdForCurrentPlayer", 0x803A3A0 },
		{ 22.40, "GiveAbility", 0x17FF37C },
		{ 22.40, "ClearAbility", 0x5D602DC },
		{ 22.40, "GiveAbilityAndActivateOnce", 0x5D6B9C0 },
		{ 22.40, "InternalTryActivateAbility", 0x5D6CA04 },
		{ 22.40, "CanActivateAbility", 0xFD1254 },
		{ 22.40, "CantBuild", 0x7D3A088 },
		{ 22.40, "ReplaceBuildingActor", 0x79B6C0C },
		{ 22.40, "OnDamageServer", 0x792E718 },
		{ 22.40, "OnRep_ZiplineState", 0x820953C },
		{ 22.40, "GetPlayerViewpoint", 0xDB5070 },
		{ 22.40, "SetTimer", 0xD5E938 },
		{ 22.40, "ReplicateActor", 0x94AE89C },
		{ 22.40, "SetChannelActor", 0x1102188 },
		{ 22.40, "CreateChannel", 0x18E4FDC },
		{ 22.40, "ActorChannelClose", 0x94A4C8C },
		{ 22.40, "CallPreReplication", 0x9370BC8 },
		{ 22.40, "SendClientAdjustment", 0x96BAE84 },
		{ 22.40, "FrameStep", 0xDF175C },
		{ 22.40, "FrameStepExplicitProperty", 0xE2F2F0 },
		{ 22.40, "ObjectArray", 0xDF12320 },
		{ 22.40, "ClientOnPawnDied", 0x82AFE98 },
		{ 22.40, "SetHasFinishedLoading", 0x1CF2518 },
		{ 22.40, "RemoveInventoryItem", 0x827E378 },
		{ 22.40, "RemoveInventoryItemFrom", 0x860 },
		{ 22.40, "GetInterfaceAddress", 0xEA1E08 },
		{ 22.40, "SetWorldFunction", 0x1B9796C },
		{ 22.40, "UpdateSafeZonesPhase", 0x769B4B8 },
		{ 22.40, "ApplyCharacterCustomization", 0x286F70C },
		// Not found, or not used on this build and unsafe to search for.
		{ 22.40, "CompletePickupAnimation", 0 },
		{ 22.40, "ActorGetNetMode", 0 },
		{ 22.40, "GIsClient", 0 },
		{ 22.40, "RebootingDelegate", 0 },
		{ 22.40, "FinishResurrection", 0 },
		{ 22.40, "SpecConstructor", 0 },
		{ 22.40, "FreeEntry", 0 },
		{ 22.40, "FreeArrayOfEntries", 0 },
		{ 22.40, "LoadAsset", 0 },
		{ 22.40, "CreateNetDriver", 0 },
		{ 22.40, "LoadPlayset", 0 },
		{ 22.40, "ChangeGameSessionId", 0 },
		{ 22.40, "AddNavigationSystemToWorld", 0 },
		{ 22.40, "ApplyGadgetData", 0 },
		{ 22.40, "RemoveGadgetData", 0 },
		{ 22.40, "CombinePickupLea", 0 },
		{ 22.40, "UpdateTrackedAttributesLea", 0 },
		{ 22.40, "CollectGarbage", 0 },
		{ 22.40, "NavSystemCleanUp", 0 },

		// 23.30. Its other addresses are in finder.h.
		{ 23.30, "RemoveInventoryItem", 0x8CD67E8 },
		{ 23.30, "RemoveInventoryItemFrom", 0x8B0 },
		{ 23.30, "GetInterfaceAddress", 0x47A7F54 },
		{ 23.30, "SetZoneToIndex", 0x82FA320 },
		{ 23.30, "UpdateSafeZonesPhase", 0x82FE524 },
		{ 23.30, "ApplyCharacterCustomization", 0x8D27BF4 },

		// 24.40
		{ 24.40, "ProcessEvent", 0xEE5B50 },
		{ 24.40, "StaticFindObject", 0x522297C },
		{ 24.40, "StaticLoadObject", 0x158FDC0 },
		{ 24.40, "Realloc", 0x6A929B0 },
		{ 24.40, "SpawnActor", 0x14FFA5C },
		{ 24.40, "InitHost", 0x7F160B0 },
		{ 24.40, "InitListen", 0x7F16608 },
		{ 24.40, "PauseBeaconRequests", 0xA0FCB68 },
		{ 24.40, "TickFlush", 0xFB9210 },
		{ 24.40, "NoMCP", 0xF0E914 },
		{ 24.40, "DispatchRequest", 0x111AA58 },
		{ 24.40, "GetMaxTickRate", 0xE91E00 },
		{ 24.40, "GetNetMode", 0xEE9400 },
		{ 24.40, "KickPlayer", 0xA0F2B54 },
		{ 24.40, "PickTeam", 0x95C7C44 },
		{ 24.40, "AddToAlivePlayers", 0x95B1760 },
		{ 24.40, "RemoveFromAlivePlayers", 0x95C9B94 },
		{ 24.40, "StartAircraftPhase", 0x95D0684 },
		{ 24.40, "EnterAircraft", 0x9A45254 },
		{ 24.40, "SetZoneToIndex", 0x95D0118 },
		{ 24.40, "GetSquadIdForCurrentPlayer", 0xA0ECC4C },
		{ 24.40, "GiveAbility", 0x8713FA8 },
		{ 24.40, "ClearAbility", 0x8708584 },
		{ 24.40, "GiveAbilityAndActivateOnce", 0x871417C },
		{ 24.40, "InternalTryActivateAbility", 0x8715398 },
		{ 24.40, "CanActivateAbility", 0x167251C },
		{ 24.40, "CantBuild", 0x9D79CA8 },
		{ 24.40, "ReplaceBuildingActor", 0x9957F8C },
		{ 24.40, "OnDamageServer", 0x98C542C },
		{ 24.40, "OnRep_ZiplineState", 0xA2E0D90 },
		{ 24.40, "GetPlayerViewpoint", 0xF036B4 },
		{ 24.40, "SetTimer", 0xEDE840 },
		{ 24.40, "ReplicateActor", 0x7ADCCC8 },
		{ 24.40, "SetChannelActor", 0xFCA0CC },
		{ 24.40, "CreateChannel", 0xFC9A64 },
		{ 24.40, "ActorChannelClose", 0x7ACFE10 },
		{ 24.40, "CallPreReplication", 0x7985388 },
		{ 24.40, "SendClientAdjustment", 0x7D516F0 },
		{ 24.40, "FrameStep", 0xEE4E18 },
		{ 24.40, "FrameStepExplicitProperty", 0x1164A94 },
		{ 24.40, "ObjectArray", 0x1015B8D0 },
		{ 24.40, "ClientOnPawnDied", 0xA3AD68C },
		{ 24.40, "SetHasFinishedLoading", 0x23ECBAC },
		{ 24.40, "RemoveInventoryItem", 0xA374B3C },
		{ 24.40, "RemoveInventoryItemFrom", 0x8B0 },
		{ 24.40, "GetInterfaceAddress", 0xF09618 },
		{ 24.40, "SetWorldFunction", 0x145DF18 },
		{ 24.40, "GlobalFunctionCallspace", 0x2005570 },
		{ 24.40, "IsServer", 0x147E044 },
		{ 24.40, "IsDedicatedServer", 0x1806720 },
		{ 24.40, "UseMakingVisibleRequest", 0xEE9380 },
		{ 24.40, "UpdateSafeZonesPhase", 0x95D52EC },
		{ 24.40, "ApplyCharacterCustomization", 0xA3DF860 },
		// Not found, or not used on this build and unsafe to search for.
		{ 24.40, "CompletePickupAnimation", 0 },
		{ 24.40, "ActorGetNetMode", 0 },
		{ 24.40, "GIsClient", 0 },
		{ 24.40, "RebootingDelegate", 0 },
		{ 24.40, "FinishResurrection", 0 },
		{ 24.40, "SpecConstructor", 0 },
		{ 24.40, "FreeEntry", 0 },
		{ 24.40, "FreeArrayOfEntries", 0 },
		{ 24.40, "LoadAsset", 0 },
		{ 24.40, "CreateNetDriver", 0 },
		{ 24.40, "LoadPlayset", 0 },
		{ 24.40, "ChangeGameSessionId", 0 },
		{ 24.40, "AddNavigationSystemToWorld", 0 },
		{ 24.40, "ApplyGadgetData", 0 },
		{ 24.40, "RemoveGadgetData", 0 },
		{ 24.40, "CombinePickupLea", 0 },
		{ 24.40, "UpdateTrackedAttributesLea", 0 },
		{ 24.40, "CollectGarbage", 0 },
		{ 24.40, "NavSystemCleanUp", 0 },

		// 25.30
		{ 25.30, "ProcessEvent", 0xDAEC10 },
		{ 25.30, "StaticFindObject", 0xCB2A50 },
		{ 25.30, "StaticLoadObject", 0x145B280 },
		{ 25.30, "Realloc", 0x6EB2884 },
		{ 25.30, "SpawnActor", 0x1016D74 },
		{ 25.30, "InitHost", 0x8812CD8 },
		{ 25.30, "InitListen", 0x7E0EC3C },
		{ 25.30, "PauseBeaconRequests", 0x973A110 },
		{ 25.30, "TickFlush", 0xDF138C },
		{ 25.30, "NoMCP", 0xD69C10 },
		{ 25.30, "DispatchRequest", 0x16EDFBC },
		{ 25.30, "GetMaxTickRate", 0xCA7640 },
		{ 25.30, "GetNetMode", 0xF1FE18 },
		{ 25.30, "KickPlayer", 0x9731650 },
		{ 25.30, "PickTeam", 0x8E8FC70 },
		{ 25.30, "AddToAlivePlayers", 0x8E83268 },
		{ 25.30, "RemoveFromAlivePlayers", 0x8E912B4 },
		{ 25.30, "StartAircraftPhase", 0 },
		{ 25.30, "EnterAircraft", 0x91FD1E4 },
		{ 25.30, "SetZoneToIndex", 0 },
		{ 25.30, "GetSquadIdForCurrentPlayer", 0x972D094 },
		{ 25.30, "GiveAbility", 0x8421368 },
		{ 25.30, "ClearAbility", 0x8416C94 },
		{ 25.30, "GiveAbilityAndActivateOnce", 0x842153C },
		{ 25.30, "InternalTryActivateAbility", 0x84224C0 },
		{ 25.30, "CanActivateAbility", 0x17C7798 },
		{ 25.30, "CantBuild", 0x947E8F0 },
		{ 25.30, "ReplaceBuildingActor", 0x9148124 },
		{ 25.30, "OnDamageServer", 0x90D8FE4 },
		{ 25.30, "OnRep_ZiplineState", 0x9893860 },
		{ 25.30, "GetPlayerViewpoint", 0x1331EE0 },
		{ 25.30, "SetTimer", 0xE11CDC },
		{ 25.30, "ReplicateActor", 0x7AE5DC4 },
		{ 25.30, "SetChannelActor", 0x11E2ED8 },
		{ 25.30, "CreateChannel", 0xF5F4EC },
		{ 25.30, "ActorChannelClose", 0x7AD529C },
		{ 25.30, "CallPreReplication", 0x79BE6F0 },
		{ 25.30, "SendClientAdjustment", 0x7CCD02C },
		{ 25.30, "FrameStep", 0xDAE378 },
		{ 25.30, "FrameStepExplicitProperty", 0xDE1424 },
		{ 25.30, "ObjectArray", 0xED27740 },
		{ 25.30, "ClientOnPawnDied", 0x9936034 },
		{ 25.30, "SetHasFinishedLoading", 0x1E625B4 },
		{ 25.30, "RemoveInventoryItem", 0x99095C4 },
		{ 25.30, "RemoveInventoryItemFrom", 0x8B8 },
		{ 25.30, "GetInterfaceAddress", 0xEBF7CC },
		{ 25.30, "SetWorldFunction", 0x1821760 },
		{ 25.30, "GlobalFunctionCallspace", 0x1D08CEC },
		{ 25.30, "IsServer", 0xF6B954 },
		{ 25.30, "IsDedicatedServer", 0xED110C },
		{ 25.30, "UseMakingVisibleRequest", 0xF1FD98 },
		// Not found, or not used on this build and unsafe to search for.
		{ 25.30, "CompletePickupAnimation", 0 },
		{ 25.30, "ActorGetNetMode", 0 },
		{ 25.30, "GIsClient", 0 },
		{ 25.30, "RebootingDelegate", 0 },
		{ 25.30, "FinishResurrection", 0 },
		{ 25.30, "SpecConstructor", 0 },
		{ 25.30, "FreeEntry", 0 },
		{ 25.30, "FreeArrayOfEntries", 0 },
		{ 25.30, "LoadAsset", 0 },
		{ 25.30, "CreateNetDriver", 0 },
		{ 25.30, "LoadPlayset", 0 },
		{ 25.30, "ChangeGameSessionId", 0 },
		{ 25.30, "AddNavigationSystemToWorld", 0 },
		{ 25.30, "ApplyGadgetData", 0 },
		{ 25.30, "RemoveGadgetData", 0 },
		{ 25.30, "CombinePickupLea", 0 },
		{ 25.30, "UpdateTrackedAttributesLea", 0 },
		{ 25.30, "CollectGarbage", 0 },
		{ 25.30, "NavSystemCleanUp", 0 },
	};

	inline const FEntry* Find(std::string_view Name)
	{
		for (auto& Entry : List)
		{
			if (Entry.Name == Name && std::abs(Fortnite_Version - Entry.Version) < 0.001)
				return &Entry;
		}

		return nullptr;
	}

	// The number as listed, or 0.
	inline uint32 GetRaw(std::string_view Name)
	{
		auto Entry = Find(Name);
		return Entry ? Entry->Rva : 0;
	}

	// The address, or 0 if this build isn't listed.
	inline uint64 Get(std::string_view Name)
	{
		auto Entry = Find(Name);
		return Entry && Entry->Rva ? __int64(GetModuleHandleW(0)) + Entry->Rva : 0;
	}

	// The address, or what the search finds if this build isn't listed.
	inline uint64 GetOr(std::string_view Name, uint64(*Search)())
	{
		return Find(Name) ? Get(Name) : Search();
	}
}
