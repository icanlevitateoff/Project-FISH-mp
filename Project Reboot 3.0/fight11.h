#pragma once

// 11.50: the game's own bots walk, pick somebody to look at and swing their pickaxe, but no bot ever picked up a gun or fought back
// (FISH, 28 December). Its looting part complains about a missing link when it starts; gamebots11.h fills that link, and whether the
// part works afterwards isn't known yet. So this gives each bot some time to find a gun and to shoot by itself. A bot that doesn't gets
// our own looting, and the fighting code of our bots (the same way the henchmen do on 26.30, guards26.h).
// Log lines start with "Fight11:" and say who did what. -nobotfight turns our part off.

#include "reboot.h"
#include "fishbots.h"
#include "walk11.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <vector>

namespace Fight11
{
	constexpr float LootGrace = 10.f;  // Seconds on the ground in which the game may find a gun for its bot.
	constexpr float ShootGrace = 1.5f; // The same for shooting at somebody it sees.
	constexpr float CalmDown = 4.f;    // After losing sight of everybody the bot's own logic goes on.
	constexpr int MaxOpened = 5;       // Containers per bot.

	struct FFighter
	{
		FishBots::Bot Bot;
		int InventoryIndex = -1;
		float LandedAt = -1.f, SeenAt = 0.f;
		bool bGameArmed = false, bWeArmed = false;
		bool bGuard = false; // A henchman (guards12.h): it doesn't loot, and leaves the other henchmen alone.

		// Looting: a container or a gun on the ground.
		FVector Goal;
		int GoalIndex = -1;
		bool bContainer = false, bWalks = false;
		float GoalSince = 0.f, OpenAt = -1.f;
		int Opened = 0;
		std::vector<int> Skipped;
		float NextCollect = 0.f;

		// Fighting.
		bool bTreeStopped = false, bMelee = false, bLoggedShot = false;
		AFortPawn* Spotted = nullptr; // Only compared.
		float SpottedAt = 0.f, FightFrom = 0.f, LastFight = 0.f, NextLook = 0.f;
		AFortWeapon* Counted = nullptr; // Only compared.
		int Ammo = 0;
		float LastShot = -100.f, TriggerFrom = -1.f;
		bool bControllerFires = false;
		int DeadGun = -1, DeadPulls = 0; // The gun that doesn't shoot, and how often in a row.
		float NoFightUntil = 0.f; // It walks first.
	};

	struct FThing { AActor* Actor; int Index; FVector Place; };
	struct FEnemy { AFortPawn* Pawn; int Index; FVector Place; int Team; bool bGuard; };

	struct FState
	{
		std::map<AController*, FFighter> Fighters;
		std::vector<FThing> Containers, Pickups;
		std::vector<FEnemy> Enemies;
		float NextContainers = 0.f, NextPickups = 0.f, NextEnemies = 0.f, NextLog = 0.f;
		int GameArmed = 0, WeArmed = 0, Opened = 0, PickedUp = 0, NoWay = 0, GameFights = 0, OurFights = 0, MeleeFights = 0, Shots = 0, Hits = 0, Dropped = 0;
		bool bControllerTrigger = false; // The trigger on the body did nothing, use the one on the controller.
	};

	inline FState State;

	inline bool IsOff()
	{
		static bool bOff = AI26::HasFlag("-nobotfight");
		return bOff;
	}

	inline std::string NameOf(FFighter& Fighter)
	{
		return Fighter.Bot.PlayerState ? Fighter.Bot.PlayerState->GetPlayerName().ToString() : "a bot";
	}

	inline AFortInventory* GetInventory(AController* Controller)
	{
		static int Offset = Controller->GetOffset("Inventory", false);
		return Offset == -1 ? nullptr : Controller->Get<AFortInventory*>(Offset);
	}

	inline bool HasGun(FFighter& Fighter)
	{
		auto& Items = Fighter.Bot.Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Item = Items.at(i);
			auto Def = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

			if (Def && FishBots::Brain::IsRealGun(Def))
				return true;
		}

		return false;
	}

	inline void Refresh(float Time)
	{
		if (Time >= State.NextContainers)
		{
			State.NextContainers = Time + 30.f;
			State.Containers.clear();
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), ABuildingContainer::StaticClass());

			for (int i = 0; i < All.Num(); ++i)
			{
				auto Container = (ABuildingContainer*)All.at(i);

				if (Container && !Container->IsActorBeingDestroyed() && !Container->IsAlreadySearched() && Container->GetSearchLootTierGroup().ComparisonIndex.Value != 0)
					State.Containers.push_back({ Container, Container->InternalIndex, Container->GetActorLocation() });
			}

			All.Free();
		}

		if (Time >= State.NextPickups)
		{
			State.NextPickups = Time + 1.f;
			State.Pickups.clear();
			auto All = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPickup::StaticClass());

			for (int i = 0; i < All.Num(); ++i)
			{
				if (auto Pickup = All.at(i); Pickup && !Pickup->IsActorBeingDestroyed())
					State.Pickups.push_back({ Pickup, Pickup->InternalIndex, Pickup->GetActorLocation() });
			}

			All.Free();
		}

		if (Time >= State.NextEnemies)
		{
			State.NextEnemies = Time + 0.25f;
			State.Enemies.clear();

			auto Add = [](AFortPawn* Pawn, AFortPlayerStateAthena* PlayerState, bool bGuard)
			{
				if (Pawn && PlayerState && !Pawn->IsActorBeingDestroyed() && Pawn->GetHealth() > 0.f)
					State.Enemies.push_back({ Pawn, Pawn->InternalIndex, Pawn->GetActorLocation(), PlayerState->GetTeamIndex(), bGuard });
			};

			auto& Players = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode())->GetAlivePlayers();

			for (int i = 0; i < Players.Num(); ++i)
			{
				if (auto Player = Players.at(i))
					Add(Player->GetMyFortPawn(), Cast<AFortPlayerStateAthena>(Player->GetPlayerState()), false);
			}

			for (auto& [Controller, Fighter] : State.Fighters)
			{
				auto& Bot = Fighter.Bot;

				// Not those still in the air.
				if (Fighter.LandedAt >= 0.f && FishBots::IsLive(Bot.Pawn, Bot.PawnIndex) && FishBots::IsLive(Controller, Bot.ControllerIndex))
					Add(Bot.Pawn, Cast<AFortPlayerStateAthena>(Controller->GetPlayerState()), Fighter.bGuard);
			}
		}
	}

	// ---------------------------------------------------------------- Looting

	inline void DropGoal(FFighter& Fighter, bool bSkip)
	{
		if (bSkip && Fighter.GoalIndex != -1)
			Fighter.Skipped.push_back(Fighter.GoalIndex);

		if (Fighter.GoalIndex != -1)
			Walk11::GetWalker(Fighter.Bot.Controller).Points.clear();

		Fighter.GoalIndex = -1;
		Fighter.bWalks = false;
		Fighter.OpenAt = -1.f;
	}

	// The bot walks for the game again, or for nobody.
	inline void StopLooting(FFighter& Fighter)
	{
		DropGoal(Fighter, false);
		Walk11::GetWalker(Fighter.Bot.Controller).bOurs = false;
	}

	inline void Collect(FFighter& Fighter, const FVector& Place, float Time)
	{
		if (Time < Fighter.NextCollect)
			return;

		Fighter.NextCollect = Time + 0.5f;
		auto& Bot = Fighter.Bot;
		bool bGot = false;

		for (auto& Thing : State.Pickups)
		{
			if (!Thing.Actor || std::abs((double)(Thing.Place.Z - Place.Z)) > 200 || FishBots::Dist2D(Thing.Place, Place) > 350)
				continue;

			if (!FishBots::IsLive(Thing.Actor, Thing.Index) || Thing.Actor->IsActorBeingDestroyed())
			{
				Thing.Actor = nullptr;
				continue;
			}

			auto Pickup = (AFortPickup*)Thing.Actor;
			auto Entry = Pickup->GetPrimaryPickupItemEntry();
			auto Def = Entry ? Entry->GetItemDefinition() : nullptr;

			if (!Def || !FishBots::MakeRoomFor(&Bot, Def, Entry->GetCount()))
				continue;

			auto Added = Bot.Inventory->AddItem(Def, nullptr, Entry->GetCount(), Entry->GetLoadedAmmo());

			if (Added.first.empty() && Added.second.empty())
				continue;

			if (++State.PickedUp <= 30)
				LOG_INFO(LogBots, "Fight11: {} picked up {}x {}.", NameOf(Fighter), Entry->GetCount(), Def->GetName());

			Thing.Actor = nullptr;
			Pickup->K2_DestroyActor();
			bGot = true;
		}

		if (!bGot)
			return;

		Bot.Inventory->Update();
		FishBots::Brain::EquipForRange(&Bot, -1.0, Time);

		if (!Fighter.bWeArmed && HasGun(Fighter))
		{
			Fighter.bWeArmed = true;
			++State.WeArmed;
		}
	}

	inline bool PickGoal(FFighter& Fighter, const FVector& Place)
	{
		auto& Bot = Fighter.Bot;
		double Best = Bot.Mind.Skill.LootRadius;
		int Index = -1;

		auto Consider = [&](const FThing& Thing, bool bContainer)
		{
			double Distance = FishBots::Dist2D(Thing.Place, Place) + 3 * std::abs((double)(Thing.Place.Z - Place.Z)); // Stairs take longer.

			if (Distance >= Best || !Thing.Actor || !FishBots::IsLive(Thing.Actor, Thing.Index) || std::find(Fighter.Skipped.begin(), Fighter.Skipped.end(), Thing.Index) != Fighter.Skipped.end())
				return;

			for (auto& [Controller, Other] : State.Fighters) // Somebody else is on the way there.
			{
				if (Other.GoalIndex == Thing.Index)
					return;
			}

			if (bContainer)
			{
				if (((ABuildingContainer*)Thing.Actor)->IsAlreadySearched() || Thing.Actor->IsActorBeingDestroyed())
					return;
			}
			else
			{
				auto Entry = ((AFortPickup*)Thing.Actor)->GetPrimaryPickupItemEntry();
				auto Def = Entry ? Entry->GetItemDefinition() : nullptr;

				if (!Def || !FishBots::Brain::IsRealGun(Def) || FishBots::Brain::Classify(Def).Rarity > Bot.Mind.Skill.MaxRarity)
					return;
			}

			Best = Distance;
			Index = Thing.Index;
			Fighter.Goal = Thing.Place;
			Fighter.bContainer = bContainer;
		};

		for (auto& Thing : State.Containers)
			Consider(Thing, true);

		if (!Fighter.bWeArmed) // Armed bots only take the guns they walk past.
		{
			for (auto& Thing : State.Pickups)
				Consider(Thing, false);
		}

		Fighter.GoalIndex = Index;
		return Index != -1;
	}

	inline void ThinkLoot(FFighter& Fighter, const FVector& Place, float Time, int& Searches)
	{
		auto& Bot = Fighter.Bot;
		auto& Walker = Walk11::GetWalker(Bot.Controller);

		if (!Fighter.bWeArmed)
		{
			if (!Fighter.bGameArmed && HasGun(Fighter))
			{
				Fighter.bGameArmed = true;

				if (++State.GameArmed <= 10)
					LOG_INFO(LogBots, "Fight11: the game got {} a gun, {:.0f} s after landing.", NameOf(Fighter), Time - Fighter.LandedAt);
			}

			if (Fighter.bGameArmed || Time - Fighter.LandedAt < LootGrace)
				return;
		}

		Collect(Fighter, Place, Time);

		// Enough, or time to leave: the walking part knows the way into the circle.
		if (FishBots::IsInStorm(Place) || (Fighter.bWeArmed && (Fighter.Opened >= MaxOpened || Time - Fighter.LandedAt > Bot.Mind.Skill.LootTime)))
		{
			if (Walker.bOurs)
				StopLooting(Fighter);

			return;
		}

		if (Fighter.GoalIndex == -1)
		{
			if (Searches >= 3)
				return;

			++Searches;

			if (!PickGoal(Fighter, Place))
			{
				Walker.bOurs = false; // Nothing here, walk on.
				return;
			}

			Fighter.GoalSince = Time;
			Fighter.bWalks = false;
			Walker.bOurs = true;
		}

		bool bNear = FishBots::Dist2D(Place, Fighter.Goal) < 230 && std::abs((double)(Place.Z - Fighter.Goal.Z)) < 220;

		if (!bNear)
		{
			bool bArrived = Fighter.bWalks && Walker.Next >= Walker.Points.size(); // At the end of its way, or stuck, but not there.

			if (bArrived || Time - Fighter.GoalSince > 40.f)
			{
				++State.NoWay;
				DropGoal(Fighter, true);
				return;
			}

			if (!Fighter.bWalks)
			{
				std::vector<FVector> Points;

				if (!Walk11::FindPath(Bot.Controller, Fighter.Goal, Points) || FishBots::Dist2D(Points.back(), Fighter.Goal) > 230 || std::abs((double)(Points.back().Z - Fighter.Goal.Z)) > 300)
				{
					++State.NoWay;
					DropGoal(Fighter, true);
					return;
				}

				Walk11::Take(Bot.Controller, Walker, std::move(Points), false, Time);
				Fighter.bWalks = true;
			}

			return;
		}

		if (!Fighter.bContainer) // Taken by Collect; if it's still there, the bot doesn't want it.
		{
			DropGoal(Fighter, true);
			return;
		}

		if (Fighter.OpenAt < 0.f)
		{
			Walker.Points.clear();
			Fighter.OpenAt = Time + 1.f; // Opening takes a moment.
			return;
		}

		if (Time < Fighter.OpenAt)
			return;

		for (auto& Thing : State.Containers)
		{
			if (Thing.Index != Fighter.GoalIndex || !Thing.Actor || !FishBots::IsLive(Thing.Actor, Thing.Index))
				continue;

			auto Container = (ABuildingContainer*)Thing.Actor;

			if (Container->IsActorBeingDestroyed() || Container->IsAlreadySearched())
				break;

			if (++State.Opened <= 20)
				LOG_INFO(LogBots, "Fight11: {} opens {}.", NameOf(Fighter), Container->GetName());

			Container->SpawnLoot(Bot.Pawn);
			Container->SetAlreadySearched(true);
			++Fighter.Opened;
			State.NextPickups = (std::min)(State.NextPickups, Time + 0.5f);
			break;
		}

		DropGoal(Fighter, true);
	}

	// ---------------------------------------------------------------- Fighting

	// While our code fights, the bot's own tree stands still and the view is ours.
	inline void SetOwnAI(FFighter& Fighter, bool bRun)
	{
		static FishBots::FnCall Stop("/Script/AIModule.BrainComponent.StopLogic"), Restart("/Script/AIModule.BrainComponent.RestartLogic"), ClearFocus("/Script/AIModule.AIController.K2_ClearFocus");
		auto& Bot = Fighter.Bot;

		if (Fighter.bTreeStopped == !bRun)
			return;

		Fighter.bTreeStopped = !bRun;
		auto Brain = Nav11::ReadObject(Bot.Controller, "BrainComponent");
		Walk11::GetWalker(Bot.Controller).bAway = !bRun;

		if (bRun)
		{
			FishBots::StopFiring(&Bot);
			FishBots::Nav::GiveViewBack(&Bot);

			if (Brain && Restart.IsValid())
				Restart.Reset().Call(Brain);

			return;
		}

		if (Brain && Stop.IsValid())
		{
			static FString Reason(L"Fight");
			Stop.Reset().Set("Reason", Reason).Call(Brain);
		}

		FishBots::Native::StopMovement(Bot.Controller);

		// FishBots::Nav::TakeView leaves the view alone on older builds.
		static int Offset = Bot.Controller->GetOffset("bSetControlRotationFromPawnOrientation", false);

		if (ClearFocus.IsValid())
			ClearFocus.Reset().Call(Bot.Controller);

		if (Offset != -1)
		{
			static auto Mask = GetFieldMask(Bot.Controller->GetProperty("bSetControlRotationFromPawnOrientation", false));
			Bot.bViewFollowedPawn = Bot.Controller->ReadBitfieldValue(Offset, Mask);
			Bot.Controller->SetBitfieldValue(Offset, Mask, false);
		}

		Bot.bViewOurs = true;
		Bot.Mind.bAimInitialised = false;
	}

	// The nearest one it sees or hears, or whoever just shot it.
	inline AFortPawn* FindEnemy(FFighter& Fighter, const FVector& Place, float Time)
	{
		auto& Bot = Fighter.Bot;
		int Team = Bot.PlayerState->GetTeamIndex();
		std::vector<std::pair<double, const FEnemy*>> Near;

		for (auto& Enemy : State.Enemies)
		{
			if ((AActor*)Enemy.Pawn == (AActor*)Bot.Pawn || (Fighter.bGuard || Enemy.bGuard ? Fighter.bGuard && Enemy.bGuard : Enemy.Team == Team))
				continue;

			double Distance = FishBots::Dist3D(Enemy.Place, Place);
			bool bShotUs = Enemy.Pawn == Bot.Mind.LastAttacker && Time - Bot.Mind.LastDamagedTime < 5.f;

			if (bShotUs)
				Distance *= 0.3;
			else if (Distance > Bot.Mind.Skill.SightRange || (Distance > Bot.Mind.Skill.HearingRange && !FishBots::Brain::InViewCone(&Bot, Place, Enemy.Place)))
				continue;

			Near.push_back({ Distance, &Enemy });
		}

		std::sort(Near.begin(), Near.end(), [](auto& A, auto& B) { return A.first < B.first; });

		for (size_t i = 0; i < Near.size() && i < 2; ++i)
		{
			auto Enemy = Near[i].second;

			if (FishBots::IsLive(Enemy->Pawn, Enemy->Index) && FishBots::Native::LineOfSightTo(Bot.Controller, Enemy->Pawn))
				return Enemy->Pawn;
		}

		return nullptr;
	}

	inline void CountShots(FFighter& Fighter, float Time)
	{
		auto Weapon = Fighter.Bot.Pawn->GetCurrentWeapon();
		int Ammo = Weapon ? Weapon->GetAmmoCount() : 0;

		if (Weapon && Weapon == Fighter.Counted && Ammo < Fighter.Ammo)
		{
			Fighter.LastShot = Time;
			State.Shots += (std::min)(Fighter.Ammo - Ammo, 3);

			if (!Fighter.bLoggedShot)
			{
				Fighter.bLoggedShot = true;
				static FLogBudget Budget{ 20 };

				if (Budget.Take())
					LOG_INFO(LogBots, "Fight11: {} shoots with {} ({}).", NameOf(Fighter), Weapon->GetName(), Fighter.bTreeStopped ? "our code" : "the game's own");
			}
		}

		Fighter.Counted = Weapon;
		Fighter.Ammo = Ammo;
	}

	// The game's trigger on the controller, for when the one on the body does nothing.
	inline void PullControllerTrigger(FFighter& Fighter)
	{
		static FishBots::FnCall Start("/Script/FortniteGame.FortAthenaAIBotController.StartFire"), Stop("/Script/FortniteGame.FortAthenaAIBotController.StopFire");
		bool bWant = State.bControllerTrigger && Fighter.Bot.bFiring;

		if (bWant == Fighter.bControllerFires || !Start.IsValid() || !Stop.IsValid())
			return;

		Fighter.bControllerFires = bWant;
		(bWant ? Start : Stop).Reset().Call(Fighter.Bot.Controller);
	}

	// Three bots pulled the trigger of loaded guns without one shot, probably the three that stood there for a minute (11.50, 31 December). Why isn't known.
	// So: put it away and take it out again, and after three times throw it away, so that the bot looks for another.
	inline void FixDeadGun(FFighter& Fighter, AFortWeapon* Weapon, float Time)
	{
		auto& Bot = Fighter.Bot;
		static FLogBudget Budget{ 20 };

		if (Fighter.DeadGun != Weapon->InternalIndex)
			Fighter.DeadPulls = 0;

		Fighter.DeadGun = Weapon->InternalIndex;
		++Fighter.DeadPulls;
		FishBots::StopFiring(&Bot);
		auto Data = Weapon->GetWeaponData();
		auto& Items = Bot.Inventory->GetItemList().GetItemInstances();
		UFortItem *Melee = nullptr, *Gun = nullptr;

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Item = Items.at(i);
			auto Def = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

			if (Def && FishBots::Brain::Classify(Def).Role == FishBots::Brain::EWeaponRole::Melee)
				Melee = Item;
			else if (Def && Def == Data)
				Gun = Item;
		}

		if (!Melee || !Gun)
			return;

		auto Name = Data->GetName();
		FishBots::Brain::Equip(&Bot, Melee);

		if (Fighter.DeadPulls >= 3)
		{
			bool bShouldUpdate = false;
			Bot.Inventory->RemoveItem(Gun->GetItemEntry()->GetItemGuid(), &bShouldUpdate, Gun->GetItemEntry()->GetCount(), true);
			Bot.Inventory->Update();
			Fighter.DeadPulls = 0;
			Fighter.bWeArmed = Fighter.bGameArmed = HasGun(Fighter);
			FishBots::SetTarget(&Bot, nullptr);
			Bot.State = FishBots::EBotState::Roaming;
			Fighter.LastFight = Time - CalmDown;
			Fighter.NoFightUntil = Time + 5.f;

			if (Budget.Take())
				LOG_INFO(LogBots, "Fight11: {} throws {} away, it doesn't shoot.", NameOf(Fighter), Name);

			return;
		}

		Bot.Mind.NextWeaponSwapTime = Time + 0.5f; // Then the brain takes the gun out again.

		if (Budget.Take())
			LOG_INFO(LogBots, "Fight11: {} puts {} away for a moment, as it doesn't shoot ({}).", NameOf(Fighter), Name, Fighter.DeadPulls);
	}

	inline void CheckTrigger(FFighter& Fighter, float Time)
	{
		if (Fighter.Bot.bFiring && Fighter.TriggerFrom < 0.f)
			Fighter.TriggerFrom = Time;

		if (Fighter.TriggerFrom < 0.f || Time - Fighter.TriggerFrom < 4.f)
			return;

		if (Fighter.LastShot < Fighter.TriggerFrom)
		{
			static FLogBudget Budget{ 8 };
			auto Weapon = Fighter.Bot.Pawn->GetCurrentWeapon();
			int Offset = Weapon ? Weapon->GetOffset("PrimaryAbilitySpecHandle", false) : -1;

			if (Budget.Take())
				LOG_WARN(LogBots, "Fight11: {} pulls the trigger of {} but no shot comes out (ammo {}, can fire {}, fire ability {}, by the {}).", NameOf(Fighter), Weapon ? Weapon->GetName() : "nothing",
					Weapon ? Weapon->GetAmmoCount() : -1, FishBots::Native::CanFire(Weapon), Offset != -1 ? Weapon->Get<int>(Offset) : -2, State.bControllerTrigger ? "controller" : "body");

			if (!State.Shots)
				State.bControllerTrigger = true;
			else if (Weapon && Weapon->GetAmmoCount() > 0 && FishBots::Brain::IsRealGun(Weapon->GetWeaponData()))
				FixDeadGun(Fighter, Weapon, Time);
		}
		else if (Fighter.DeadPulls && Fighter.Counted && Fighter.Counted->InternalIndex == Fighter.DeadGun)
		{
			Fighter.DeadPulls = 0;
			LOG_INFO(LogBots, "Fight11: {}'s gun shoots again.", NameOf(Fighter));
		}

		Fighter.TriggerFrom = -1.f;
	}

	// Without a gun, against somebody right next to it.
	inline void ThinkMelee(FFighter& Fighter, const FVector& Place, float Time)
	{
		auto& Bot = Fighter.Bot;
		auto Where = Bot.Target->GetActorLocation();
		double Distance = FishBots::Dist3D(Place, Where);
		auto Goal = FishBots::LookAt(Place, Where);
		float Off = FishBots::Brain::TurnTowards(&Bot, (float)Goal.Yaw, (float)Goal.Pitch, Time);

		if (Distance > 130)
			FishBots::MoveTowards(&Bot, Where, false);

		FishBots::Brain::Fire(&Bot, Distance < 260 && Off < 30.f);
	}

	inline void StartFight(FFighter& Fighter, AFortPawn* Enemy, bool bMelee, const FVector& Place, float Time)
	{
		auto& Bot = Fighter.Bot;
		StopLooting(Fighter);
		SetOwnAI(Fighter, false);
		FishBots::SetTarget(&Bot, Enemy);
		Bot.TargetSpottedTime = Fighter.SpottedAt;
		Bot.State = FishBots::EBotState::Fighting;
		Fighter.bMelee = bMelee;
		Fighter.FightFrom = Fighter.LastFight = Time;
		Fighter.TriggerFrom = -1.f;
		++(bMelee ? State.MeleeFights : State.OurFights);
		static FLogBudget Budget{ 30 };

		if (Budget.Take())
		{
			auto Weapon = Bot.Pawn->GetCurrentWeapon();
			LOG_INFO(LogBots, "Fight11: {} (team {}) fights {} at {:.0f} with {}.", NameOf(Fighter), (int)Bot.PlayerState->GetTeamIndex(), Enemy->GetName(), FishBots::Dist3D(Place, Enemy->GetActorLocation()),
				Weapon ? Weapon->GetName() : "nothing");
		}
	}

	// True while the bot is in a fight, by whoever's code.
	inline bool ThinkFight(FFighter& Fighter, const FVector& Place, float Time)
	{
		auto& Bot = Fighter.Bot;
		bool bFights = Bot.State == FishBots::EBotState::Fighting;

		// Three bots spent a minute "in a fight" on one spot, with somebody they could see but not hit or reach, and died there (11.50,
		// 31 December). While it fights nobody walks the bot, so it gives up and gets on first.
		if (bFights && !Fighter.bGuard && Time - Walk11::GetWalker(Bot.Controller).OriginSince > 20.f && Time - Fighter.LastShot > 10.f && Time - Fighter.FightFrom > 10.f)
		{
			static FLogBudget Budget{ 20 };

			if (Budget.Take())
				LOG_INFO(LogBots, "Fight11: {} gives up a fight{} that goes nowhere.", NameOf(Fighter), Fighter.bMelee ? " with the pickaxe" : "");

			FishBots::StopFiring(&Bot);
			FishBots::SetTarget(&Bot, nullptr);
			Bot.State = FishBots::EBotState::Roaming;
			Fighter.LastFight = Time - CalmDown;
			Fighter.NoFightUntil = Time + 15.f;
			bFights = false;
		}

		if (bFights && Fighter.bMelee)
		{
			if (!Bot.Target || Bot.Target->IsActorBeingDestroyed() || Bot.Target->GetHealth() <= 0.f || FishBots::Dist3D(Place, Bot.Target->GetActorLocation()) > 1000 || Time - Fighter.LastFight > 12.f)
			{
				FishBots::StopFiring(&Bot);
				FishBots::SetTarget(&Bot, nullptr);
				Bot.State = FishBots::EBotState::Roaming;
				Fighter.LastFight = Time - CalmDown; // Rather look for a gun now.
				Fighter.NextLook = Time + 3.f;
			}
			else
				ThinkMelee(Fighter, Place, Time);
		}
		else if (bFights)
		{
			Fighter.LastFight = Time;
			FishBots::Brain::ThinkCombat(&Bot, Time);
			CheckTrigger(Fighter, Time);
		}
		else if (Time >= Fighter.NextLook && Time >= Fighter.NoFightUntil)
		{
			Fighter.NextLook = Time + FishBots::SkillRandom(0.25f, 0.35f);
			auto Enemy = FindEnemy(Fighter, Place, Time);

			if (Enemy != Fighter.Spotted)
			{
				Fighter.Spotted = Enemy;
				Fighter.SpottedAt = Time;
			}

			if (Enemy)
			{
				bool bGun = HasGun(Fighter);
				bool bGrace = !Fighter.bTreeStopped && Time - Fighter.SpottedAt < ShootGrace;

				if (!bGrace && !Fighter.bTreeStopped && Time - Fighter.LastShot < 3.f)
				{
					static AFortPawn* Last = nullptr; // Only compared.

					if (Last != Bot.Pawn)
						++State.GameFights;

					Last = Bot.Pawn;
				}
				else if (!bGrace && bGun)
				{
					FishBots::Brain::EquipForRange(&Bot, FishBots::Dist3D(Place, Enemy->GetActorLocation()), Time);

					if (Bot.bHasWeapon)
						StartFight(Fighter, Enemy, false, Place, Time);
				}
				else if (!bGrace && FishBots::Dist3D(Place, Enemy->GetActorLocation()) < 700)
					StartFight(Fighter, Enemy, true, Place, Time);
			}
		}

		PullControllerTrigger(Fighter);
		FishBots::Brain::TickScope(&Bot, Time);

		if (Bot.State == FishBots::EBotState::Fighting)
			return true;

		if (Fighter.bTreeStopped)
		{
			FishBots::StopFiring(&Bot);

			if (Time - Fighter.LastFight < CalmDown)
				return true;

			SetOwnAI(Fighter, true);
		}

		return false;
	}

	// ---------------------------------------------------------------- From gamebots11.h

	inline void OnHit(AFortPawn* Shooter, AFortPawn* Victim)
	{
		for (auto& [Controller, Fighter] : State.Fighters)
		{
			auto& Bot = Fighter.Bot;

			if ((AFortPawn*)Bot.Pawn == Shooter)
			{
				++State.Hits;

				// The brain corrects its aim with these. Without them it took every shot for a miss and aimed better and better.
				auto Weapon = Shooter->GetCurrentWeapon();
				auto Def = Weapon ? (UFortWeaponItemDefinition*)Weapon->GetWeaponData() : nullptr;

				if (Fighter.bTreeStopped && Def && FishBots::Brain::IsRealGun(Def) && !FishBots::CountShotgunHit(&Bot, Victim, 0.f))
					FishBots::CountHit(&Bot);
			}

			if ((AFortPawn*)Bot.Pawn != Victim)
				continue;

			auto Where = Shooter->GetActorLocation();
			FishBots::SetLastAttacker(&Bot, Shooter);
			FishBots::SetLastEnemy(&Bot, Shooter);
			Bot.LastHitTime = Bot.Mind.LastDamagedTime = Bot.Mind.LastEnemySeenTime = FishBots::Now();
			Bot.Mind.LastEnemyX = Where.X;
			Bot.Mind.LastEnemyY = Where.Y;
			Bot.Mind.LastEnemyZ = Where.Z;
		}
	}

	// What a dead bot carried.
	inline void DropGear(AController* Controller, const FVector& Place)
	{
		auto Found = State.Fighters.find(Controller);

		if (Found == State.Fighters.end())
			return;

		auto Inventory = Found->second.Bot.Inventory;
		bool bLive = Inventory && FishBots::IsLive(Inventory, Found->second.InventoryIndex);
		State.Fighters.erase(Found);

		if (!bLive)
			return;

		auto& Items = Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Entry = Items.at(i) ? Items.at(i)->GetItemEntry() : nullptr;
			auto Def = Entry ? Entry->GetItemDefinition() : nullptr;

			if (!Def)
				continue;

			auto Role = FishBots::Brain::Classify(Def).Role;
			auto Path = Def->GetPathName();

			if (Role == FishBots::Brain::EWeaponRole::Melee || Path.find("BuildingItemData") != std::string::npos || Path.find("EditTool") != std::string::npos)
				continue;

			AFortPickup::SpawnPickup(Entry, Place, EFortPickupSourceTypeFlag::GetPlayerValue(), EFortPickupSpawnSource::GetPlayerEliminationValue(), nullptr, nullptr, true);
			++State.Dropped;
		}
	}

	struct FTick { float Time; bool (*IsOnBus)(AActor*); };

	inline void TickUnguarded(const FTick& Tick)
	{
		float Time = Tick.Time;
		int Searches = 0, Armed = 0, Looting = 0, Fighting = 0, Landed = 0;

		// The aim starts out made for 26.30's guns and is corrected as they shoot. Here 474 shots hit where 300 should have (30 December).
		static bool bAimSet = false;

		if (!bAimSet)
		{
			bAimSet = true;

			for (auto& Aim : FishBots::TierAim)
				Aim.Scale *= 0.6f;
		}

		FishBots::bMoveMethodConfirmed = true; // Steering the body works on this build (walk11.h).
		Refresh(Time);

		for (auto& [Controller, Index] : Walk11::State.Bots)
		{
			if (!FishBots::IsLive(Controller, Index) || Controller->IsActorBeingDestroyed())
				continue;

			if (Tick.IsOnBus(Controller))
			{
				State.Fighters.erase(Controller); // It stood on the ground of the lobby a moment ago, that was no landing.
				continue;
			}

			auto Pawn = Cast<AFortPlayerPawnAthena>(Controller->GetPawn());
			auto PlayerState = Cast<AFortPlayerStateAthena>(Controller->GetPlayerState());
			auto Inventory = GetInventory(Controller);

			if (!Pawn || !PlayerState || !Inventory || Pawn->IsActorBeingDestroyed() || Pawn->GetHealth() <= 0.f)
				continue;

			auto& Fighter = State.Fighters[Controller];
			auto& Bot = Fighter.Bot;

			if (Bot.Pawn != Pawn || Bot.PawnIndex != Pawn->InternalIndex || Bot.ControllerIndex != Index)
			{
				Fighter = {};
				Bot.Controller = Controller;
				Bot.ControllerIndex = Index;
				Bot.Pawn = Pawn;
				Bot.PawnIndex = Pawn->InternalIndex;
				Bot.PlayerState = PlayerState;
				Bot.State = FishBots::EBotState::Roaming;
				FishBots::Brain::AssignSkill(&Bot);
				Bot.Mind.Skill.BuildChance = 0.f; // Not tried on this build.
				Bot.Mind.Skill.bRampRushes = false;
			}

			Bot.PlayerState = PlayerState;
			Bot.Inventory = Inventory;
			Fighter.InventoryIndex = Inventory->InternalIndex;
			Fighter.SeenAt = Time;
			Fighter.bGuard = Nav11::IsGuard(Controller);
			FishBots::ForgetFreedRefs(&Bot);

			if (Fighter.LandedAt < 0.f)
			{
				if (FishBots::Native::GetMovementMode(Pawn) != 1 || Walk11::GetWalker(Controller).bDrops)
					continue;

				Fighter.LandedAt = Time;
			}

			auto Place = Pawn->GetActorLocation();
			++Landed;
			CountShots(Fighter, Time);
			bool bFights = ThinkFight(Fighter, Place, Time);

			if (!bFights && !Fighter.bGuard && Time >= Bot.NextThinkTime)
			{
				Bot.NextThinkTime = Time + FishBots::SkillRandom(0.2f, 0.3f); // Not all of them in the same frame.
				ThinkLoot(Fighter, Place, Time, Searches);
			}

			Fighting += bFights;
			Looting += Fighter.GoalIndex != -1;
			Armed += Fighter.bWeArmed || Fighter.bGameArmed;
		}

		std::erase_if(State.Fighters, [&](const auto& Pair) { return Time - Pair.second.SeenAt > 5.f; });

		if (Time >= State.NextLog && Landed)
		{
			State.NextLog = Time + 10.f;
			LOG_INFO(LogBots, "Fight11: {} bots on the ground, {} with a gun ({} so far by the game, {} by us), {} looting, {} fighting; {} containers opened, {} things picked up, {} not reachable; fights {} by the game, {} by us, {} with the pickaxe; {} shots, {} hits, {} things dropped.",
				Landed, Armed, State.GameArmed, State.WeArmed, Looting, Fighting, State.Opened, State.PickedUp, State.NoWay, State.GameFights, State.OurFights, State.MeleeFights, State.Shots, State.Hits, State.Dropped);
			LOG_INFO(LogBots, "Fight11: aim corrected by {:.2f} {:.2f} {:.2f}.", FishBots::TierAim[0].Scale, FishBots::TierAim[1].Scale, FishBots::TierAim[2].Scale);
		}
	}

	inline void Tick(float Time, bool bInMatch, bool (*IsOnBus)(AActor*))
	{
		static int Failed = 0;

		if (Failed >= 3 || !bInMatch || IsOff())
			return;

		FTick Tick{ Time, IsOnBus };
		void* Address = nullptr;

		if (!FishBots::RunGuarded([](void* Context) { TickUnguarded(*(FTick*)Context); }, &Tick, &Address))
		{
			++Failed;
			LOG_ERROR(LogBots, "Fight11: caught a crash at exe+0x{:x}{}.", __int64(Address) - __int64(GetModuleHandleW(0)), Failed >= 3 ? "; bots only do what the game tells them until the server restarts" : "");
		}
	}
}
