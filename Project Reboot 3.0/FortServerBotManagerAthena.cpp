#include "FortServerBotManagerAthena.h"
#include "bots.h"
#include "ai.h"
#include "finder.h"
#include "nav11.h"

AFortPlayerPawnAthena* UFortServerBotManagerAthena::SpawnBotHook(UFortServerBotManagerAthena* BotManager, FVector& InSpawnLocation, FRotator& InSpawnRotation,
	UFortAthenaAIBotCustomizationData* InBotData, FFortAthenaAIBotRunTimeCustomizationData& InRuntimeBotData)
{
	auto Caller = __int64(_ReturnAddress());
	auto Base = __int64(GetModuleHandleW(0));
	static bool bIs1200 = RvaOnBuild(12.00, 0x190A110) != 0;
	static auto MutatorsCall = bIs1200 ? 0 : (__int64)SpawnBotRet();

	// The mutator makes the match's own bots.
	if (!BotMutator || (bIs1200 ? Caller > Base + 0x190A110 && Caller < Base + 0x190A633 : Caller == MutatorsCall))
		return SpawnBotOriginal(BotManager, InSpawnLocation, InSpawnRotation, InBotData, InRuntimeBotData);

	// Anybody else wants a henchman or boss. The game's own way gives it its gun, name and behaviour tree; ours below only the looks.
	++GuardsAsked;
	auto Guard = InBotData ? SpawnBotOriginal(BotManager, InSpawnLocation, InSpawnRotation, InBotData, InRuntimeBotData) : nullptr;

	if (GuardsAsked <= 20)
		LOG_INFO(LogBots, "Guards12: {} asked for by exe+0x{:x}: {}.", InBotData ? InBotData->GetName() : "nobody", Caller - Base, Guard ? Guard->GetName() : "the game made none");

	auto Remember = [](AFortPlayerPawnAthena* Body)
	{
		Nav11::Guards[Body] = Body->InternalIndex;

		if (auto Controller = Body->GetController())
			Nav11::Guards[Controller] = Controller->InternalIndex;
	};

	if (Guard)
	{
		Remember(Guard);
		return Guard;
	}

	if (bIs1200 || !InBotData) // The way below was never tried there.
		return nullptr;

	AActor* SpawnLocator = GetWorld()->SpawnActor<APawn>(APawn::StaticClass(), InSpawnLocation, InSpawnRotation.Quaternion());
	auto PawnClass = InBotData->Get<UClass*>(InBotData->GetOffset("PawnClass"));
	auto Pawn = BotMutator->SpawnBot(PawnClass , SpawnLocator, InSpawnLocation, InSpawnRotation, true);

	if (!Pawn)
		return nullptr;

	Remember(Pawn);
	auto PC = Pawn->GetController();
	auto PlayerState = Pawn->GetPlayerState();
	auto BotNameSettings = InBotData->Get<UFortBotNameSettings*>(InBotData->GetOffset("BotNameSettings"));
	Pawn->TeleportTo(InSpawnLocation, InSpawnRotation);//idfk????

	auto SkinOverRide = InBotData->GetCharacterCustomization()->GetCustomizationLoadout()->GetCharacter();

	if (SkinOverRide->GetName() == "CID_556_Athena_Commando_F_RebirthDefaultA")
	{
		if (InBotData->GetFullName().contains("Alter"))
		{
			SkinOverRide = LoadObject<UFortItemDefinition>("/Game/Athena/Items/Cosmetics/Characters/CID_NPC_Athena_Commando_M_HenchmanBad.CID_NPC_Athena_Commando_M_HenchmanBad");
		}
		else if (InBotData->GetFullName().contains("Ego"))
		{
			SkinOverRide = LoadObject<UFortItemDefinition>("/Game/Athena/Items/Cosmetics/Characters/CID_NPC_Athena_Commando_M_HenchmanGood.CID_NPC_Athena_Commando_M_HenchmanGood");
		}
		else if (InBotData->GetFullName().contains("Box")) //s13
		{
			SkinOverRide = LoadObject<UFortItemDefinition>("/Game/Athena/Items/Cosmetics/Characters/CID_NPC_Athena_Commando_M_Scrapyard.CID_NPC_Athena_Commando_M_Scrapyard");
		}
	}
	else
	{
		if (InBotData->GetFullName().contains("Yatch") && Fortnite_Version >= 12.30 && Fortnite_Version <= 12.61)
		{
			SkinOverRide = LoadObject<UFortItemDefinition>("/Game/Athena/AI/MANG/BotData/BotData_MANG_POI_HDP.BotData_MANG_POI_HDP");
		}
		else
		{
			SkinOverRide = InBotData->GetCharacterCustomization()->GetCustomizationLoadout()->GetCharacter();
		}
	}

	auto HeroDefinition = SkinOverRide->Get(SkinOverRide->GetOffset("HeroDefinition"));
	ApplyHID(Pawn, HeroDefinition, true);

	FString OverrideName = UKismetTextLibrary::Conv_TextToString(BotNameSettings->GetOverrideName());
	*reinterpret_cast<FString*>(__int64(PlayerState) + PlayerState->GetOffset("PlayerNamePrivate")) = OverrideName;
	PC->GetPlayerState()->OnRep_PlayerName();

	return Pawn;
}