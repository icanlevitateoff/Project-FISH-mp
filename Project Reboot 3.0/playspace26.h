#pragma once

// 25.30: machines and bounty boards say on the server that their menu is open, but the player's game drops that. It passes "a
// conversation began" on through the event router of the match's playspace, and there isn't one: 26.30's server makes a playspace by
// itself when the match loads, 25.30's never does (FISH, 13:05 on 27 December). So make it here: the actor, and the manager on the
// game state that finds it. ("Playspace:" lines on both sides, -noplayspace)

#include "reboot.h"
#include "fishbots.h"
#include "net26.h"
#include "selftest.h"
#include <string>

namespace Playspace26
{
	inline UObject* GetManager(UObject* GameState)
	{
		static auto Class = FindObject<UClass>(L"/Script/PlayspaceSystem.PlayspaceManagerComponent");
		SelfTest::Params Get("/Script/Engine.Actor.GetComponentByClass");
		return Class && Get.Set<UClass*>("ComponentClass", Class).Call(GameState) ? Get.Get<UObject*>("ReturnValue", nullptr) : nullptr;
	}

	inline std::string Describe(UObject* GameState)
	{
		auto Manager = GetManager(GameState);
		auto Root = Manager ? SelfTest::GetObjectProp(Manager, "RootPlayspace") : nullptr;
		auto Router = Root ? SelfTest::GetObjectProp(Root, "EventRouter") : nullptr;
		return std::format("manager {}, playspace {}, may have a router {}, router {}", Manager ? Manager->GetName() : "none", Root ? Root->GetName() : "none",
			Root && SelfTest::ReadBit(Root, "bShouldCreateEventRouter"), Router ? Router->GetName() : "none");
	}

	// Server.
	inline void Make(AActor* GameState)
	{
		static auto ManagerClass = FindObject<UClass>(L"/Script/PlayspaceSystem.PlayspaceManagerComponent");
		static auto PlayspaceClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayspace");
		auto Manager = GetManager(GameState);

		if (!ManagerClass || !PlayspaceClass)
		{
			LOG_WARN(LogDev, "Playspace: the classes aren't there (manager {}, playspace {}).", ManagerClass != nullptr, PlayspaceClass != nullptr);
			return;
		}

		if (!Manager)
		{
			SelfTest::Params Add("/Script/Engine.Actor.AddComponentByClass");
			Add.Set<UClass*>("Class", ManagerClass).Call(GameState);
			Manager = Add.Get<UObject*>("ReturnValue", nullptr);

			if (!Manager)
			{
				LOG_WARN(LogDev, "Playspace: can't add a manager to {}.", GameState->GetName());
				return;
			}

			SelfTest::Params("/Script/Engine.ActorComponent.SetIsReplicated").Set<bool>("ShouldReplicate", true).Call(Manager);
			LOG_INFO(LogDev, "Playspace: added {}.", Manager->GetName());
		}

		int RootOffset = Manager->GetOffset("RootPlayspace", false);

		if (RootOffset == -1)
		{
			LOG_WARN(LogDev, "Playspace: the manager has no RootPlayspace.");
			return;
		}

		auto Root = (AActor*)Manager->Get<UObject*>(RootOffset);

		if (!Root)
		{
			Root = GetWorld()->SpawnActor<AActor>(PlayspaceClass, FVector(0, 0, 0), FQuat(), FVector(1, 1, 1), CreateSpawnParameters(ESpawnActorCollisionHandlingMethod::AlwaysSpawn));

			if (!Root)
			{
				LOG_WARN(LogDev, "Playspace: couldn't make one.");
				return;
			}

			if (!Manager->Get<UObject*>(RootOffset)) // the actor may have told the manager itself
				Manager->Get<UObject*>(RootOffset) = Root;
		}

		int RouterOffset = Root->GetOffset("bShouldCreateEventRouter", false);

		if (RouterOffset != -1)
			Root->SetBitfieldValue(RouterOffset, GetFieldMask(Root->GetProperty("bShouldCreateEventRouter", false)), true);

		SelfTest::Params("/Script/Engine.Actor.SetReplicates").Set<bool>("bInReplicates", true).Call(Root);
		FishBots::Native::SetAlwaysRelevant(Root, true);
		Net26::WakeForReplication(Root, "playspace");
		GameState->ForceNetUpdate();
	}

	// Both sides, about every second. The server makes it, and the player's game only writes down what it got.
	inline void Look(bool bServer)
	{
		static bool bOff = !HasLateFixes() && !Is2800() || std::string(GetCommandLineA()).find("-noplayspace") != std::string::npos;
		static ULONGLONG Next = 0;
		static UObject* LastGameState = nullptr;
		static std::string Last;
		static FLogBudget Budget{ 20 };

		if (bOff || GetTickCount64() < Next || !GetWorld())
			return;

		Next = GetTickCount64() + 1000;
		auto GameState = (AActor*)GetWorld()->GetGameState();
		static auto GameStateClass = FindObject<UClass>(L"/Script/FortniteGame.FortGameStateAthena");

		if (!GameState || !GameStateClass || !GameState->IsA(GameStateClass))
			return;

		if (bServer && Fortnite_Version < 26 && GameState != LastGameState)
		{
			LastGameState = GameState;
			void* Address = nullptr;

			if (!FishBots::RunGuarded([](void* Context) { Make((AActor*)Context); }, GameState, &Address))
				LOG_ERROR(LogDev, "Playspace: caught a crash at exe+0x{:x}.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}

		auto Now = Describe(GameState);

		if (Now != Last && Budget.Take())
			LOG_INFO(LogDev, "Playspace: {}.", Now);

		Last = Now;
	}
}
