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
		// 11.50. Everything else is found by the searches.
		{ 11.50, "AddNavigationSystemToWorld", 0x385C2F0 },

		// 12.00. The search finds another class's constructor, which left every ability entry without its ability: nothing
		// could be searched, jumping failed and the server crashed at the first death. MakeNewSpec fills the entry in itself.
		{ 12.00, "SpecConstructor", 0 },

		// 21.10. What isn't listed is found by the searches, and was compared with 22.40's.
		{ 21.10, "GetNetMode", 0xE01464 }, // the search gave an address outside the exe
		{ 21.10, "PickTeam", 0x674E738 },
		{ 21.10, "AddToAlivePlayers", 0x673B444 },
		{ 21.10, "RemoveFromAlivePlayers", 0x675028C },
		{ 21.10, "StartAircraftPhase", 0x6754C0C },
		{ 21.10, "GetSquadIdForCurrentPlayer", 0x6E44164 },
		{ 21.10, "PauseBeaconRequests", 0x6E523A8 },
		{ 21.10, "StaticLoadObject", 0x16ADDA0 },
		{ 21.10, "OnDamageServer", 0x72A4C0C }, // the search finds a piece of it that never runs, so breaking things gave no materials
		{ 21.10, "ClientOnPawnDied", 0x74FD84C }, // the same
		{ 21.10, "FrameStepExplicitProperty", 0xFCD418 },
		{ 21.10, "SetWorldFunction", 0xF7939C },
		{ 21.10, "SetHasFinishedLoading", 0x18913B0 },
		{ 21.10, "RemoveInventoryItem", 0x7001B48 },
		{ 21.10, "RemoveInventoryItemFrom", 0x838 },
		{ 21.10, "CanActivateAbility", 0 }, // as on 22.40
		{ 21.10, "CompletePickupAnimation", 0 }, // pickup26.h does it, as on 22.40

		// 22.30. What isn't listed is found by the searches.
		{ 22.30, "UpdateSafeZonesPhase", 0x79A27C4 },
		{ 22.30, "SetZoneToIndex", 0x7990984 },
		{ 22.30, "StaticLoadObject", 0x15C652C },
		{ 22.30, "ProcessEvent", 0x10344E8 },
		{ 22.30, "SpawnActor", 0xECCC04 },
		{ 22.30, "InitListen", 0x6556F94 },
		{ 22.30, "PauseBeaconRequests", 0x8245E90 },
		{ 22.30, "GetMaxTickRate", 0x1073388 },
		{ 22.30, "GetNetMode", 0xE53D80 },
		{ 22.30, "PickTeam", 0x79973B0 },
		{ 22.30, "AddToAlivePlayers", 0x79833CC },
		{ 22.30, "RemoveFromAlivePlayers", 0x7998FB0 },
		{ 22.30, "StartAircraftPhase", 0x799E604 },
		{ 22.30, "GiveAbility", 0x19263D8 },
		{ 22.30, "GiveAbilityAndActivateOnce", 0x61D6FD0 },
		{ 22.30, "ClearAbility", 0x61CC2E4 }, // the search found the one that looks an ability up
		{ 22.30, "InternalTryActivateAbility", 0x61D8014 },
		{ 22.30, "CantBuild", 0x7F9D1A4 },
		{ 22.30, "OnDamageServer", 0x7B9D22C },
		{ 22.30, "SetChannelActor", 0xF455BC },
		{ 22.30, "CreateChannel", 0x192DF2C },
		{ 22.30, "ActorChannelClose", 0x94DDF9C },
		{ 22.30, "CallPreReplication", 0x93CFFFC },
		{ 22.30, "SendClientAdjustment", 0x96B6B98 },
		{ 22.30, "FrameStep", 0x1036658 },
		{ 22.30, "FrameStepExplicitProperty", 0x48B0F54 },
		{ 22.30, "ClientOnPawnDied", 0x844F0F0 },
		{ 22.30, "SetHasFinishedLoading", 0x144B80C },
		{ 22.30, "RemoveInventoryItem", 0x84216B4 },
		{ 22.30, "RemoveInventoryItemFrom", 0x860 },
		{ 22.30, "GetInterfaceAddress", 0xEB8BD8 },
		{ 22.30, "SetWorldFunction", 0x1AF36AC },
		{ 22.30, "ApplyCharacterCustomization", 0x8474904 },
		{ 22.30, "CanActivateAbility", 0 }, // as on 22.40
		{ 22.30, "CompletePickupAnimation", 0 },
		{ 22.30, "CollectGarbage", 0 },
		{ 22.30, "RebootingDelegate", 0 },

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
		{ 22.40, "SetZoneToIndex", 0x76895BC },
		{ 22.40, "GetSquadIdForCurrentPlayer", 0x803A3A0 },
		{ 22.40, "GiveAbility", 0x17FF37C },
		{ 22.40, "ClearAbility", 0x5D602DC },
		{ 22.40, "GiveAbilityAndActivateOnce", 0x5D6B9C0 },
		{ 22.40, "InternalTryActivateAbility", 0x5D6CA04 },
		{ 22.40, "CanActivateAbility", 0 }, // no hook: the search finds the constructor of all abilities. Hooked, no blueprint ability ran any more: no pickaxe hits, no tactical sprint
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
		{ 23.30, "SetZoneToIndex", 0x82ED47C },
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
		{ 24.40, "SetZoneToIndex", 0x95C04A4 },
		{ 24.40, "GetSquadIdForCurrentPlayer", 0xA0ECC4C },
		{ 24.40, "GiveAbility", 0x8713FA8 },
		{ 24.40, "ClearAbility", 0x8708584 },
		{ 24.40, "GiveAbilityAndActivateOnce", 0x871417C },
		{ 24.40, "InternalTryActivateAbility", 0x8715398 },
		{ 24.40, "CanActivateAbility", 0 }, // as on 22.40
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
		{ 24.40, "ApplyGadgetData", 0x9B43770 }, // those of the Athena gadgets, which call the plain ones (0x9F1E8D8, 0x9F1FA38)
		{ 24.40, "RemoveGadgetData", 0x9B43800 },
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
		{ 25.30, "CanActivateAbility", 0 }, // as on 22.40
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

		// 27.11 (Season OG)
		{ 27.11, "ProcessEvent", 0x38ED014 },
		{ 27.11, "StaticFindObject", 0x1216928 },
		{ 27.11, "StaticLoadObject", 0x180EA08 },
		{ 27.11, "Realloc", 0x400828C },
		{ 27.11, "SpawnActor", 0x175F618 },
		{ 27.11, "InitHost", 0x76E858C },
		{ 27.11, "InitListen", 0x76E8F0C },
		{ 27.11, "PauseBeaconRequests", 0x9DBE568 },
		{ 27.11, "TickFlush", 0xFE8F18 },
		{ 27.11, "NoMCP", 0x113F85C },
		{ 27.11, "DispatchRequest", 0x165FA74 },
		{ 27.11, "GetMaxTickRate", 0x17580C4 },
		{ 27.11, "GetNetMode", 0x1623498 },
		{ 27.11, "KickPlayer", 0x9DB2360 },
		{ 27.11, "PickTeam", 0x90FABDC },
		{ 27.11, "AddToAlivePlayers", 0x90E5D9C },
		{ 27.11, "StartAircraftPhase", 0 },
		{ 27.11, "EnterAircraft", 0x958F200 },
		{ 27.11, "SetZoneToIndex", 0 },
		{ 27.11, "GetSquadIdForCurrentPlayer", 0x90FB61C },
		{ 27.11, "GiveAbility", 0x7EED830 },
		{ 27.11, "ClearAbility", 0xFE8BAC },
		{ 27.11, "GiveAbilityAndActivateOnce", 0x7EEDBF4 },
		{ 27.11, "InternalTryActivateAbility", 0x7EEE7B0 },
		{ 27.11, "CantBuild", 0 },
		{ 27.11, "ReplaceBuildingActor", 0x9489080 },
		{ 27.11, "OnDamageServer", 0x941D8D8 },
		{ 27.11, "OnRep_ZiplineState", 0x9F90B10 },
		{ 27.11, "GetPlayerViewpoint", 0x39C10C8 },
		{ 27.11, "SetTimer", 0x10FA358 },
		{ 27.11, "ReplicateActor", 0x71F4C00 },
		{ 27.11, "SetChannelActor", 0x1344E10 },
		{ 27.11, "CreateChannel", 0x1121038 },
		{ 27.11, "ActorChannelClose", 0x71E4E80 },
		{ 27.11, "CallPreReplication", 0x70470B8 },
		{ 27.11, "SendClientAdjustment", 0x74BF52C },
		{ 27.11, "FrameStepExplicitProperty", 0x11F48E8 },
		{ 27.11, "ClientOnPawnDied", 0xA0864BC },
		{ 27.11, "SetHasFinishedLoading", 0x2FB379C },
		{ 27.11, "RemoveInventoryItem", 0xA042A5C },
		{ 27.11, "GetInterfaceAddress", 0xF9C610 },
		{ 27.11, "SetWorldFunction", 0x220C84C },
		{ 27.11, "UseMakingVisibleRequest", 0x1140F0C },
		{ 27.11, "CollectGarbage", 0x17018FC },
		{ 27.11, "NavSystemCleanUp", 0x1E0CD3C },
		{ 27.11, "RebootingDelegate", 0x944DA83 },
		{ 27.11, "ChangeGameSessionId", 0x34E8684 },
		{ 27.11, "LoadPlayset", 0xA0C54C4 },
		{ 27.11, "SetGamePhase", 0xA4BD354 },
		{ 27.11, "SetAircrafts", 0xA4BD210 },
		{ 27.11, "FrameStep", 0x1168F7C },
		{ 27.11, "ObjectArray", 0x10AC4F80 },
		{ 27.11, "CanActivateAbility", 0 }, // as on 22.40
		{ 27.11, "RemoveFromAlivePlayers", 0x90FDCB4 },
		{ 27.11, "RemoveInventoryItemFrom", 0x8B8 },
		{ 27.11, "IsServer", 0x39571B0 },
		{ 27.11, "IsDedicatedServer", 0x175A4FC },
		{ 27.11, "GlobalFunctionCallspace", 0x2416FBC },
		{ 27.11, "StartSafeZones", 0xA4BE4CC },
		// Not found, or not used on this build and unsafe to search for.
		{ 27.11, "ApplyCharacterCustomization", 0xA0B82B4 },
		{ 27.11, "CompletePickupAnimation", 0 },
		{ 27.11, "ActorGetNetMode", 0 },
		{ 27.11, "GIsClient", 0 },
		{ 27.11, "FinishResurrection", 0 },
		{ 27.11, "SpecConstructor", 0 },
		{ 27.11, "FreeEntry", 0 },
		{ 27.11, "FreeArrayOfEntries", 0 },
		{ 27.11, "LoadAsset", 0 },
		{ 27.11, "CreateNetDriver", 0 },
		{ 27.11, "AddNavigationSystemToWorld", 0 },
		{ 27.11, "ApplyGadgetData", 0 },
		{ 27.11, "RemoveGadgetData", 0 },
		{ 27.11, "CombinePickupLea", 0 },
		{ 27.11, "UpdateTrackedAttributesLea", 0 },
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
