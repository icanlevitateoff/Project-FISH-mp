#pragma once

// 11.00 to 19.40: traps and launch pads placed where there's no floor or wall yet. The player sees a preview of the missing piece and the
// game asks the server for both at once (ServerCreateBuildingAndSpawnDeco), but its own half can't create the piece here, like the normal
// building request (28 December, 12.61). So we build the piece and then let the game put the trap on it.
// Log lines start with "Deco:".

#include "reboot.h"
#include "BuildingSMActor.h"
#include "fishbots.h"
#include "FortGameStateAthena.h"
#include "FortKismetLibrary.h"
#include "FortPlayerController.h"
#include "FortPlayerPawn.h"
#include "FortPlayerStateAthena.h"
#include <format>
#include <string>

namespace Deco11
{
	inline void (*Original)(UObject*, FFrame*, void*) = nullptr;

	enum EAttachment : uint8 { Floor, Wall, Ceiling, Corner, All, WallThenFloor };

	// The plain piece a trap of this kind hangs on. Traps for ceilings use a floor, one storey up.
	inline UClass* GetPiece(uint8 Attachment, int Material)
	{
		static const wchar_t* Folders[] = { L"Wood", L"Stone", L"Metal" };
		static const wchar_t* Letters[] = { L"W", L"S", L"M" };
		std::wstring Name = std::wstring(L"PBWA_") + Letters[Material] + (Attachment == Wall || Attachment == WallThenFloor ? L"1_Solid" : L"1_Floor");
		auto Path = std::wstring(L"/Game/Building/ActorBlueprints/Player/") + Folders[Material] + L"/L1/" + Name + L"." + Name + L"_C";
		return FindObject<UClass>(Path.c_str());
	}

	// Which piece, and paid with what: wood, stone or metal, the first the player has enough of. Nullptr when none.
	inline UClass* Choose(AFortPlayerController* Controller, uint8 Attachment, UFortItem*& Paid)
	{
		Paid = nullptr;

		if (Controller->DoesBuildFree())
			return GetPiece(Attachment, 0);

		for (int Material = 0; Material < 3; ++Material)
		{
			auto Definition = UFortKismetLibrary::K2_GetResourceItemDefinition((EFortResourceType)Material);
			auto Item = Definition ? Controller->GetWorldInventory()->FindItemInstance(Definition) : nullptr;

			if (!Item || Item->GetItemEntry()->GetCount() < 10)
				continue;

			if (auto Class = GetPiece(Attachment, Material))
			{
				Paid = Item;
				return Class;
			}
		}

		return nullptr;
	}

	inline ABuildingSMActor* Build(AFortPlayerController* Controller, UClass* Class, const FVector& Place, const FRotator& Rotation)
	{
		static __int64 (*CantBuild)(UObject*, UObject*, FVector, FRotator, char, TArray<ABuildingSMActor*>*, char*) = decltype(CantBuild)(Addresses::CantBuild);
		auto State = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		auto Support = GameState ? GameState->GetStructuralSupportSystem() : nullptr;

		if (!State || (Support && !Support->IsWorldLocValid(Place)))
			return nullptr;

		TArray<ABuildingSMActor*> InTheWay;
		char Unused;

		if (CantBuild && CantBuild(GetWorld(), Class, Place, Rotation, false, &InTheWay, &Unused))
		{
			InTheWay.Free();
			return nullptr;
		}

		FRotator Turn = Rotation;
		FTransform Transform{};
		Transform.Translation = Place;
		Transform.Rotation = Turn.Quaternion();
		Transform.Scale3D = { 1, 1, 1 };
		auto Piece = GetWorld()->SpawnActor<ABuildingSMActor>(Class, Transform);

		for (int i = 0; Piece && i < InTheWay.Num(); ++i)
			InTheWay.at(i)->K2_DestroyActor();

		InTheWay.Free();

		if (!Piece)
			return nullptr;

		Piece->SetPlayerPlaced(true);
		Piece->InitializeBuildingActor(Controller, Piece, true);
		Piece->SetTeam(State->GetTeamIndex());
		return Piece;
	}

	// What became of the request, for the log.
	inline std::string Place(AActor* Tool, uint8* Sent, bool& bDone)
	{
		static std::string Path = "/Script/FortniteGame.FortDecoTool.ServerCreateBuildingAndSpawnDeco";
		static int BuildingPlace = FindOffsetStruct(Path, "BuildingLocation", false), BuildingTurn = FindOffsetStruct(Path, "BuildingRotation", false),
			TrapPlace = FindOffsetStruct(Path, "Location", false), TrapTurn = FindOffsetStruct(Path, "Rotation", false), Kind = FindOffsetStruct(Path, "InBuildingAttachmentType", false);
		static FishBots::FnCall Spawn("/Script/FortniteGame.FortDecoTool.ServerSpawnDeco");

		if (BuildingPlace == -1 || BuildingTurn == -1 || TrapPlace == -1 || TrapTurn == -1 || Kind == -1 || !Spawn.IsValid() || Spawn.Offset("AttachedActor") == -1)
			return std::format("this build's request looks different ({} {} {} {} {}, function {})", BuildingPlace, BuildingTurn, TrapPlace, TrapTurn, Kind, Spawn.IsValid());

		auto Pawn = Cast<AFortPlayerPawn>(Tool->GetOwner());
		auto Controller = Pawn ? Cast<AFortPlayerController>(Pawn->GetController()) : nullptr;

		if (!Controller || !Controller->GetWorldInventory())
			return "no player holds the trap";

		auto Attachment = *(Sent + Kind);
		UFortItem* Paid = nullptr;
		auto Class = Choose(Controller, Attachment, Paid);

		if (!Class)
			return "not enough materials for the piece under it";

		auto Piece = Build(Controller, Class, *(FVector*)(Sent + BuildingPlace), *(FRotator*)(Sent + BuildingTurn));

		if (!Piece)
			return std::format("{} can't be built there", Class->GetName());

		if (Paid)
		{
			bool bShouldUpdate = false;
			Controller->GetWorldInventory()->RemoveItem(Paid->GetItemEntry()->GetItemGuid(), &bShouldUpdate, 10);

			if (bShouldUpdate)
				Controller->GetWorldInventory()->Update();
		}

		bDone = true;
		Spawn.Reset().Set("Location", *(FVector*)(Sent + TrapPlace)).Set("Rotation", *(FRotator*)(Sent + TrapTurn)).Set<AActor*>("AttachedActor", Piece).Set<uint8>("InBuildingAttachmentType", Attachment).Call(Tool);
		return std::format("built {}, then asked the game for the trap (kind {})", Piece->GetName(), (int)Attachment);
	}

	inline void Hook(UObject* Context, FFrame* Stack, void* Ret)
	{
		bool bDone = false;
		auto Result = Place((AActor*)Context, (uint8*)Stack->Locals, bDone);
		static FLogBudget Budget{ 20 };

		if (Budget.Take())
			LOG_INFO(LogDev, "Deco: {}: {}.", Context->GetName(), Result);

		if (!bDone)
			Original(Context, Stack, Ret);
	}

	inline void Install()
	{
		if (Fortnite_Version < 11 || Fortnite_Version >= 20)
			return;

		auto Default = FindObject(L"/Script/FortniteGame.Default__FortDecoTool");
		auto Function = FindObject<UFunction>(L"/Script/FortniteGame.FortDecoTool.ServerCreateBuildingAndSpawnDeco");

		if (Default && Function)
			Hooking::MinHook::Hook(Default, Function, Hook, (PVOID*)&Original, false, true);
	}
}
