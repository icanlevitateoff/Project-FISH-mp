#pragma once

// 26.30 emotes. The game's own server code for ServerPlayEmoteItem is an empty stub in this exe, so do its job here:
//  - Each emote's ability stays on the player instead of being removed the moment it ends. The client still needs it, with
//    the emote it plays, to finish: a pawn counts its running emotes, and only the right "emote stopped" takes one off.
//  - Other players see the emote through LastReplicatedEmoteExecuted on the pawn.
//  - When it ends, everything the emote changed on the pawn is put back.

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include "FortPawn.h"
#include "bytecodedump26.h"
#include "emotejump26.h"
#include "finder.h"
#include "hooking.h"
#include <cmath>
#include <map>
#include <vector>
#include <utility>

namespace Emotes26
{
	inline bool IsSupported()
	{
		return std::abs(Fortnite_Version - 26.30) < 0.001;
	}

	// Pawn fields without a usable name in this exe: how many emotes are running, and which one.
	inline int& GetEmoteCount(UObject* Pawn) { return Pawn->Get<int>(0xEB0); }
	inline UObject*& GetCurrentEmote(UObject* Pawn) { return Pawn->Get<UObject*>(0xEC0); }

	inline void SetReplicatedEmote(AActor* Pawn, UObject* Emote)
	{
		static int NamedOffset = Pawn->GetOffset("LastReplicatedEmoteExecuted", false);
		Pawn->Get<UObject*>(NamedOffset != -1 ? NamedOffset : 0xEC8) = Emote;
		Pawn->ForceNetUpdate();
	}

	inline void ClearFlag(UObject* Pawn, const char* Name)
	{
		int Offset = Pawn->GetOffset(Name, false);

		if (Offset != -1)
			Pawn->SetBitfieldValue(Offset, GetFieldMask(Pawn->GetProperty(Name, false)), false);
	}

	// Cancels the running emote, on the server and the client.
	inline void Cancel(UAbilitySystemComponent* ASC)
	{
		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int InstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "NonReplicatedInstances", false);
		static int ReplicatedInstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ReplicatedInstances", false);
		static auto CancelFn = FindObject<UFunction>(L"/Script/GameplayAbilities.GameplayAbility.K2_CancelAbility");

		if (ActiveCountOffset == -1 || !CancelFn)
			return;

		std::vector<UObject*> Instances; // Cancelling changes the list of abilities, so collect them first.

		LoopSpecs(ASC, [&](FGameplayAbilitySpec* Spec) {
			auto Ability = Spec->GetAbility();

			if (!Ability || *((uint8*)Spec + ActiveCountOffset) == 0 || !Ability->GetName().contains("GAB_Emote"))
				return;

			for (int Offset : { InstancesOffset, ReplicatedInstancesOffset })
			{
				if (Offset == -1)
					continue;

				auto& List = *(TArray<UObject*>*)((uint8*)Spec + Offset);

				for (int i = 0; i < List.Num(); ++i)
				{
					if (List.at(i))
						Instances.push_back(List.at(i));
				}
			}
		});

		for (auto Instance : Instances)
			Instance->ProcessEvent(CancelFn);
	}

	// "Does this player own the emote?" The game looks it up in the player's locker, which the server doesn't have. It only said yes
	// while it knew no outfit for the player either, and no otherwise (03:16 on 25 December). The only caller is the check whether
	// an emote may start.
	inline bool __fastcall OwnsEmoteHook(UObject* Emote, UObject* Controller)
	{
		return true;
	}

	inline void Install()
	{
		auto Addr = RvaOnBuild(26.30, 0x7ED6798);

		if (Addr && *(uint32*)Addr == 0x245C8948) // mov [rsp+18h], rbx
			Hooking::MinHook::Hook((PVOID)Addr, (PVOID)OwnsEmoteHook, nullptr, "OwnsEmote");
	}

	// Ability: the default object of the emote ability. Returns false if it didn't start.
	inline bool Start(UAbilitySystemComponent* ASC, AActor* Pawn, UObject* Ability, UObject* Emote)
	{
		static std::map<std::pair<UObject*, UObject*>, int> Handles; // ability system and emote -> the ability we gave for it
		static auto KeyStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.PredictionKey");

		if (!KeyStruct || !UAbilitySystemComponent::GiveAbilityOriginal)
			return false;

		BytecodeDump26::DumpClass(Ability); // Once per run: its script decides what "stopped" means.

		FGameplayAbilitySpecHandle Handle{ Handles[{ ASC, Emote }] };
		auto Spec = Handle.Handle ? ASC->FindAbilitySpecFromHandle(Handle) : nullptr;

		if (!Spec || Spec->GetAbility() != Ability)
		{
			auto NewSpec = MakeNewSpec((UClass*)Ability, Emote, true);

			if (!NewSpec)
				return false;

			Handle = {};
			UAbilitySystemComponent::GiveAbilityOriginal(ASC, &Handle, __int64(NewSpec));
			Handles[{ ASC, Emote }] = Handle.Handle;
		}

		UObject* Instance = nullptr;
		bool bStarted = false;
		int KeySize = KeyStruct->GetPropertiesSize();

		// An empty prediction key: the server starts it and tells the client.
		if (KeySize == 0x10 && UAbilitySystemComponent::InternalTryActivateAbilityOriginal)
			bStarted = UAbilitySystemComponent::InternalTryActivateAbilityOriginal(ASC, Handle, PadHex10{}, &Instance, nullptr, nullptr);
		else if (KeySize == 0x18 && UAbilitySystemComponent::InternalTryActivateAbilityOriginal2)
			bStarted = UAbilitySystemComponent::InternalTryActivateAbilityOriginal2(ASC, Handle, PadHex18{}, &Instance, nullptr, nullptr);

		static int SourceOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "SourceObject", false);
		auto Given = ASC->FindAbilitySpecFromHandle(Handle);
		auto Source = Given && SourceOffset != -1 ? GetSpecSource(Given, SourceOffset) : nullptr;

		LOG_INFO(LogDev, "Emotes: {} (the ability has {}) with ability handle {}: {}, the pawn counts {}.", Emote->GetName(), Source ? Source->GetName() : "NO EMOTE", Handle.Handle, bStarted ? "started" : "DID NOT START", GetEmoteCount(Pawn));

		if (bStarted)
			SetReplicatedEmote(Pawn, Emote);

		return bStarted;
	}

	// The emote's ability has ended on the server.
	inline void Finish(AActor* Pawn)
	{
		static auto StoppedFn = FindObject<UFunction>(L"/Script/FortniteGame.FortPawn.EmoteStopped");
		int Count = GetEmoteCount(Pawn);

		if (Count > 0 && Count <= 16 && StoppedFn) // The ability's own script normally did this.
		{
			uint8 Params[32]{};
			*(UObject**)Params = GetCurrentEmote(Pawn);
			Pawn->ProcessEvent(StoppedFn, Params);
		}

		for (auto Name : { "bMovingEmote", "bMovingEmoteForwardOnly", "bMovingEmoteFollowingOnly", "bMovingEmoteSkipLandingFX" })
			ClearFlag(Pawn, Name);

		int SpeedOffset = Pawn->GetOffset("EmoteWalkSpeed", false);

		if (SpeedOffset != -1)
			Pawn->Get<float>(SpeedOffset) = 0.f;

		LOG_INFO(LogDev, "Emotes: ended, the pawn counted {} and now {}.", Count, GetEmoteCount(Pawn));
		EmoteJump26::Reset(Pawn, "server, the emote ended");
		SetReplicatedEmote(Pawn, nullptr);
	}
}
