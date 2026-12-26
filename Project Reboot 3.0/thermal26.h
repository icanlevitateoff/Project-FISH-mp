#pragma once

// 26.30, the player's side: thermal taffy. Its effect ends on time on both sides, but the look stays on the screen (16:35 on
// 26 December): the looping cue that draws it isn't told to stop. So once the ability is over, tell it, and take away what is left.

#include "reboot.h"
#include "bytecodedump26.h"
#include "GameplayStatics.h"
#include "hidingprop26.h"
#include "selftest.h"
#include "UObjectArray.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Thermal26
{
	constexpr const char* AbilityName = "Thermal"; // GA_Athena_ThermalTaffy_PostProcess, and the ones that share its parent

	// The scopes and the tank have thermal looks of their own.
	inline bool IsOurs(const std::string& Name)
	{
		return Name.contains("Thermal") && !Name.contains("ThermalVision") && !Name.contains("Tank") && !Name.contains("DMR");
	}

	// Tells the cues that draw it to stop. Returns how many there are.
	inline int StopCues(UObject* Pawn)
	{
		int Count = 0;

		for (auto Path : { L"/Game/Athena/GameplayCueNotifies/GCNL_Athena_Thermal_PostProcess.GCNL_Athena_Thermal_PostProcess_C",
			L"/Game/Athena/GameplayCueNotifies/GCNL_Athena_Flopper_Thermal_PostProcess.GCNL_Athena_Flopper_Thermal_PostProcess_C" })
		{
			auto Class = FindObject<UClass>(Path);

			if (!Class)
				continue;

			auto Cues = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Cues.Num(); ++i)
			{
				auto Cue = Cues.at(i);

				if (!Cue)
					continue;

				SelfTest::Params Remove("/Script/GameplayAbilities.GameplayCueNotify_Actor.OnRemove"), Hide("/Script/Engine.Actor.SetActorHiddenInGame");
				bool bCalled = Remove.Set<UObject*>("MyTarget", Pawn).Call(Cue);
				Hide.Set<bool>("bNewHidden", true).Call(Cue);
				++Count;
				LOG_INFO(LogInit, "[Thermal] told {} to stop: {}, its answer {}.", Cue->GetName(), bCalled, Remove.Get<bool>("ReturnValue", false));
				BytecodeDump26::DumpClass(Cue, true); // to do it the game's way later
			}

			Cues.Free();
		}

		return Count;
	}

	// The camera's own effects.
	inline int RemoveModifiers()
	{
		auto Camera = SelfTest::GetObjectProp(SelfTest::GetLocalPC(), "PlayerCameraManager");
		int Offset = Camera ? Camera->GetOffset("ModifierList", false) : -1, Count = 0;

		if (Offset == -1)
			return -1;

		std::vector<UObject*> Found;
		auto& List = Camera->Get<TArray<UObject*>>(Offset);

		for (int i = 0; i < List.Num(); ++i)
		{
			if (List.at(i) && IsOurs(((UObject*)List.at(i)->ClassPrivate)->GetName()))
				Found.push_back(List.at(i));
		}

		for (auto Modifier : Found)
		{
			bool bCalled = SelfTest::Params("/Script/Engine.PlayerCameraManager.RemoveCameraModifier").Set<UObject*>("ModifierToRemove", Modifier).Call(Camera);
			LOG_INFO(LogInit, "[Thermal] removed {} from the camera: {}.", Modifier->GetName(), bCalled);
			++Count;
		}

		return Count;
	}

	// The materials laid over the picture. Looks at all objects, so only once for each time it wears off.
	inline int RemoveMaterials()
	{
		static auto CameraClass = FindObject<UClass>(L"/Script/Engine.CameraComponent"), PostClass = FindObject<UClass>(L"/Script/Engine.PostProcessComponent");
		static int ListOffset = FindOffsetStruct("/Script/Engine.PostProcessSettings", "WeightedBlendables", false);
		struct FBlendable { float Weight; UObject* Object; };
		int Count = 0;

		if (!CameraClass || !PostClass || ListOffset == -1 || !ChunkedObjects)
			return -1;

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object || !Object->ClassPrivate)
				continue;

			bool bCamera = Object->IsA(CameraClass);

			if (!bCamera && !Object->IsA(PostClass))
				continue;

			int Offset = Object->GetOffset(bCamera ? "PostProcessSettings" : "Settings", false);

			if (Offset == -1)
				continue;

			auto& List = *(TArray<FBlendable>*)((uint8*)Object + Offset + ListOffset);

			for (int j = 0; j < List.Num() && j < 32; ++j)
			{
				auto& Blendable = List.at(j);

				if (!Blendable.Object || Blendable.Weight <= 0.f || !IsOurs(Blendable.Object->GetName()))
					continue;

				Blendable.Weight = 0.f;
				LOG_INFO(LogInit, "[Thermal] switched {} off on {}.", Blendable.Object->GetName(), Object->GetName());
				++Count;
			}
		}

		return Count;
	}

	inline void TickLocal()
	{
		static ULONGLONG Next = 0, EndedAt = 0;
		static bool bOn = false, bToldCues = false;

		if (std::abs(Fortnite_Version - 26.30) > 0.001 || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 300;
		auto Pawn = SelfTest::GetLocalPawn();
		auto ASC = SelfTest::GetASC();

		if (!Pawn || !ASC)
			return;

		auto Running = HidingProp26::GetRunning(ASC, AbilityName);
		bool bNow = std::any_of(Running.begin(), Running.end(), [](auto& Ability) { return Ability.Name.contains("PostProcess"); });

		if (bNow)
		{
			if (!bOn)
				LOG_INFO(LogInit, "[Thermal] on.");

			bOn = true;
			EndedAt = 0;
			return;
		}

		if (!bOn)
			return;

		if (!EndedAt)
		{
			EndedAt = GetTickCount64();
			bToldCues = false;
			return;
		}

		// The game gets a moment to do it itself.
		if (GetTickCount64() - EndedAt < 800)
			return;

		if (!bToldCues)
		{
			bToldCues = true;
			LOG_INFO(LogInit, "[Thermal] over; {} cues were still there.", StopCues(Pawn));
			return;
		}

		bOn = false;
		EndedAt = 0;
		int Modifiers = RemoveModifiers(), Materials = RemoveMaterials();
		LOG_INFO(LogInit, "[Thermal] left on the camera: {} effects, {} materials.", Modifiers, Materials);
	}
}
