#pragma once

// 26.30: after an emote the character can't jump. The emote's animation keeps moving the character after the emote has
// ended, so a jump gets no height, the character never lands, and every later jump is refused as a second one.
// Used by the client for its own pawn and by the server.

#include "reboot.h"

namespace EmoteJump26
{
	inline UObject* GetObjectProperty(UObject* Object, const char* Name)
	{
		int Offset = Object ? Object->GetOffset(Name, false) : -1;
		return Offset == -1 ? nullptr : Object->Get<UObject*>(Offset);
	}

	inline UObject* GetAnimInstance(UObject* Pawn)
	{
		static auto GetAnimInstanceFn = FindObject<UFunction>(L"/Script/Engine.SkeletalMeshComponent.GetAnimInstance");
		static auto MeshClass = FindObject<UClass>(L"/Script/Engine.SkeletalMeshComponent");
		auto Mesh = GetObjectProperty(Pawn, "Mesh");
		UObject* AnimInstance = nullptr;

		if (Mesh && MeshClass && GetAnimInstanceFn && Mesh->IsA(MeshClass))
			Mesh->ProcessEvent(GetAnimInstanceFn, &AnimInstance);

		return AnimInstance;
	}

	// Stops every running montage at once and forgets the jump that never left the ground. Pawn must be a character.
	inline void Reset(UObject* Pawn, const char* Why)
	{
		static auto MontageStopFn = FindObject<UFunction>(L"/Script/Engine.AnimInstance.Montage_Stop");
		static auto StopJumpingFn = FindObject<UFunction>(L"/Script/Engine.Character.StopJumping");
		static int Logged = 0;
		auto AnimInstance = GetAnimInstance(Pawn);

		if (AnimInstance && MontageStopFn)
		{
			struct { float BlendOutTime; UObject* Montage; } StopParams{ 0.f, nullptr }; // No montage: all of them.
			AnimInstance->ProcessEvent(MontageStopFn, &StopParams);
		}

		if (StopJumpingFn)
			Pawn->ProcessEvent(StopJumpingFn);

		int CountOffset = Pawn->GetOffset("JumpCurrentCount", false);
		int OldCount = CountOffset == -1 ? -1 : Pawn->Get<int>(CountOffset);

		if (CountOffset != -1)
			Pawn->Get<int>(CountOffset) = 0;

		if (Logged++ < 30)
			LOG_INFO(LogDev, "[Emote] {}: stopped the animations of {} ({}), jump count {} -> 0.", Why, Pawn->GetName(), AnimInstance ? "ok" : "none found", OldCount);
	}
}
