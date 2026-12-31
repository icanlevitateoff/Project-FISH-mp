#pragma once

// 26.30: henchmen and bosses fight. The game's own AI walks its rounds, but it never shoots here: like the player bots' AI it picks
// its gun from slots that nothing fills in this exe. So when one of them sees somebody, it gets the fighting code of our bots, and
// its own AI goes on once the fight is over. They use the inventory and gun of npcloot26.h. (-noguardfights turns this off.)

#include "reboot.h"
#include "fishbots.h"
#include "npcloot26.h"
#include "finder.h"
#include "hooking.h"
#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <string>

namespace Guards26
{
	constexpr float SightRange = 6000.f; // cm
	constexpr float CalmDown = 5.f; // seconds after losing sight of everybody

	struct FGuard
	{
		FishBots::Bot Bot;
		int Serial = 0;
		bool bOurs = false; // its own AI is stopped
		float LastFight = 0.f;
		bool bShot = false; // its first shot is in the log
		float NextLook = 0.f; // whether its gun really fires
		float NextRepair = 0.f;
		int Repairs = 0, Misfires = 0;
		ULONGLONG RefusedSince = 0; // its gun said no since then
		AFortPawn* LoggedTarget = nullptr; // only compared
		float HitChance = 0.f; // at 20 m, for those whose aim gets worse with the distance like the match bots'
		ULONGLONG SeenAt = 0; // still on the list of characters
	};

	inline std::map<int, FGuard> Guards; // by the pawn's place in the object array
	inline bool bFailed = false;

	inline bool Fights(const std::string& PawnName)
	{
		auto Name = NpcLoot26::Lower(PawnName);
		return Name.find("heistguard") != std::string::npos || Name.find("vampire") != std::string::npos;
	}

	// Everything the pawn's state says, for finding out why a gun won't fire.
	inline std::string Describe(AFortPlayerPawnAthena* Pawn)
	{
		auto Base = (uint8*)Pawn;
		std::string Text = std::format("871:{:x} eb0:{} 1c8b:{:x} 1c8c:{:x} 2610:{:x}, tags", Base[0x871], *(int*)(Base + 0xEB0), Base[0x1C8B], Base[0x1C8C], Base[0x2610]);
		static FishBots::FnCall GetTags("/Script/GameplayTags.BlueprintGameplayTagLibrary.GetOwnedGameplayTags");
		static auto Library = FindObject<UObject>("/Script/GameplayTags.Default__BlueprintGameplayTagLibrary");
		static int Offset = GetTags.IsValid() ? (GetTags.Offset("TagContainer") != -1 ? GetTags.Offset("TagContainer") : GetTags.Offset("ReturnValue")) : -1;

		if (!Library || Offset == -1)
			return Text + " unknown";

		struct { UObject* Object; void* Interface; } Asset{ Pawn, Base + 0x6C0 };
		GetTags.Reset().Set("TagContainerInterface", Asset).Call(Library);
		auto& Tags = *(TArray<int>*)((uint8*)GetTags.Params.data() + Offset); // 4 bytes each in this exe

		for (int i = 0; i < Tags.Num() && i < 60; ++i)
		{
			FName Name{};
			memcpy(&Name, &Tags.Data[i], 4);
			Text += " " + Name.ToString();
		}

		return Text;
	}

	// A boss that is being shot at had its gun refuse for the whole fight: something about being hit blocks firing, and here it never
	// let go. So a guard's gun may only refuse for a moment.
	inline bool (*CanFireOriginal)(AFortWeapon* Weapon, bool bPrimary) = nullptr;

	inline bool CanFireHook(AFortWeapon* Weapon, bool bPrimary)
	{
		bool bResult = CanFireOriginal(Weapon, bPrimary);

		if (bFailed || Guards.empty())
			return bResult;

		auto Owner = ((AActor*)Weapon)->GetOwner();

		for (auto& [Index, Guard] : Guards)
		{
			auto Pawn = Guard.Bot.Pawn;

			if (!Pawn || !Owner || (Owner != (UObject*)Pawn && Owner != (UObject*)Guard.Bot.Controller))
				continue;

			if (bResult)
			{
				Guard.RefusedSince = 0;
				return true;
			}

			auto Now = GetTickCount64();

			if (!Guard.RefusedSince)
				Guard.RefusedSince = Now;

			if (!Guard.bOurs || Now - Guard.RefusedSince < 600 || Weapon->GetAmmoCount() <= 0)
				return false;

			static FLogBudget Budget{ 12 };

			if (Budget.Take())
				LOG_INFO(LogDev, "Guards: {} may fire anyway, its gun refused for {} ms ({}).", Pawn->GetName(), Now - Guard.RefusedSince, Describe(Pawn));

			return true;
		}

		return bResult; // Not a guard's. This said no to everybody else for as long as there was a guard.
	}

	// A gun gets its shooting ability while it's taken in hand, and only then. If that didn't work it never shoots, which happened to
	// the bosses, so put it away: the fighting code takes it again. The second time it gets a new one.
	inline void RepairGun(FGuard& Guard, float Time, const char* Why)
	{
		static FLogBudget Budget{ 30 };
		static auto MeleeClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponMeleeItemDefinition");
		auto& Bot = Guard.Bot;
		auto Weapon = Bot.Pawn->GetCurrentWeapon();

		if (!Weapon || !Bot.Inventory || Time < Guard.NextRepair || Guard.Repairs >= 6)
			return;

		auto Definition = Weapon->GetWeaponData();

		if (!Definition || !FishBots::Brain::IsGun(Definition))
			return;

		Guard.NextRepair = Time + 2.f;
		++Guard.Repairs;
		static int HandleOffset = Weapon->GetOffset("PrimaryAbilitySpecHandle", false);
		static int InstigatorOffset = Weapon->GetOffset("Instigator", false);
		auto Instigator = InstigatorOffset == -1 ? nullptr : Weapon->Get<UObject*>(InstigatorOffset);

		if (Budget.Take())
			LOG_INFO(LogDev, "Guards: {} gets its {} again ({}, try {}): fire ability {}, held by {}, owner {}.", Bot.Pawn->GetName(), Definition->GetName(), Why, Guard.Repairs,
				HandleOffset == -1 ? 0 : Weapon->Get<int>(HandleOffset), Instigator ? Instigator->GetName() : "nobody", ((AActor*)Weapon)->GetOwner() ? ((AActor*)Weapon)->GetOwner()->GetName() : "nobody");

		FishBots::StopFiring(&Bot);

		// The ability goes to whoever this says.
		if (InstigatorOffset != -1 && !Instigator)
			Weapon->Get<UObject*>(InstigatorOffset) = Bot.Pawn;

		UFortItem* Pickaxe = nullptr;
		auto& Items = Bot.Inventory->GetItemList().GetItemInstances();

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Def = Items.at(i) ? Items.at(i)->GetItemEntry()->GetItemDefinition() : nullptr;

			if (Def && MeleeClass && Def->IsA(MeleeClass))
				Pickaxe = Items.at(i);
		}

		if (Pickaxe)
			Bot.Pawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)Pickaxe->GetItemEntry()->GetItemDefinition(), Pickaxe->GetItemEntry()->GetItemGuid());

		if (Guard.Repairs >= 2 || !Pickaxe)
		{
			auto Guid = Weapon->GetItemEntryGuid();
			bool bUpdate = false;
			Bot.Inventory->RemoveItem(Guid, &bUpdate, 1, true);
			Bot.Inventory->AddItem(Definition, &bUpdate, 1, (std::max)(Weapon->GetAmmoCount(), 20));
			Bot.Inventory->Update();

			for (int i = 0; i < Items.Num() && !Pickaxe; ++i) // the fighting code sees no difference to the old one
			{
				auto Entry = Items.at(i) ? Items.at(i)->GetItemEntry() : nullptr;

				if (Entry && Entry->GetItemDefinition() == Definition)
				{
					Bot.Pawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)Definition, Entry->GetItemGuid());
					break;
				}
			}
		}

		Bot.Mind.NextWeaponSwapTime = Time + 0.25f;
	}

	inline bool HasFireAbility(AFortWeapon* Weapon)
	{
		static int Offset = Weapon->GetOffset("PrimaryAbilitySpecHandle", false);
		return Offset == -1 || Weapon->Get<int>(Offset) != -1;
	}

	inline void HookCanFire()
	{
		static bool bDone = false;

		if (bDone)
			return;

		bDone = true;

		if (auto Address = RvaOnBuild(26.30, 0x8C9F694))
			Hooking::MinHook::Hook((PVOID)Address, (PVOID)CanFireHook, (PVOID*)&CanFireOriginal, "FortWeapon CanFire");
	}

	// The guard's own AI. Stopped, it keeps its tree and can go on with it later.
	inline void SetOwnAI(FGuard& Guard, bool bRun)
	{
		static FishBots::FnCall Stop("/Script/AIModule.BrainComponent.StopLogic"), Restart("/Script/AIModule.BrainComponent.RestartLogic");
		static FishBots::FnCall StopMovement("/Script/Engine.Controller.StopMovement");
		auto& Bot = Guard.Bot;
		int Offset = Bot.Controller->GetOffset("BrainComponent", false);
		auto Brain = Offset == -1 ? nullptr : Bot.Controller->Get<UObject*>(Offset);

		if (bRun)
		{
			FishBots::StopFiring(&Bot);
			FishBots::Nav::GiveViewBack(&Bot);

			if (Brain)
				Restart.Reset().Call(Brain);
		}
		else
		{
			if (Brain)
			{
				FString Reason(L"Fight");
				Stop.Reset().Set("Reason", Reason).Call(Brain);
			}

			StopMovement.Reset().Call(Bot.Controller);
		}

		Guard.bOurs = !bRun;
	}

	inline void Prepare(FGuard& Guard, const NpcLoot26::FNpc& Npc)
	{
		auto& Bot = Guard.Bot;
		Guard.Serial = Npc.Serial;
		Bot.Pawn = (AFortPlayerPawnAthena*)Npc.Pawn;
		Bot.PawnIndex = Npc.Index;
		Bot.Inventory = Npc.Inventory;
		Bot.State = FishBots::EBotState::Roaming;

		// They have no player state. The fighting code only asks it for a team, and the class default is on nobody's.
		Bot.PlayerState = Cast<AFortPlayerStateAthena>(((APawn*)Npc.Pawn)->GetPlayerState());

		if (!Bot.PlayerState)
			Bot.PlayerState = (AFortPlayerStateAthena*)FindObject<UObject>("/Script/FortniteGame.Default__FortPlayerStateAthena");

		auto& Skill = Bot.Mind.Skill;
		bool bBoss = NpcLoot26::Lower(Npc.Name).find("boss") != std::string::npos || Bosses28::FindBoss(Npc.Index, Npc.Serial);
		Skill = FishBots::MakeSkill(bBoss ? 0.6f : FishBots::SkillRandom(0.3f, 0.45f));
		// FISH, twice: henchmen's aim is too good. So they get what FISH set for ordinary match bots: 9 to 12% of the shots at 20 m,
		// fewer further away. (A bit more is asked for, since moving targets and the gun's spread take about a third.)
		Skill.HitChance = bBoss ? 0.4f : FishBots::SkillRandom(0.13f, 0.17f);
		Skill.HeadshotChance = bBoss ? 0.12f : 0.03f;
		Guard.HitChance = bBoss ? 0.f : Skill.HitChance;
		Skill.SightRange = SightRange;
		Skill.BuildChance = 0.f;
		Skill.bRampRushes = false;
		Skill.Aggression = 0.6f; // goes to where it last saw somebody
		Bot.Mind.LastHealthAndShield = FishBots::Brain::HealthAndShield(Bot.Pawn);
	}

	// Whoever hurt it is an enemy, also from further away than it sees. Hits on our bots are counted by name, on guards they aren't.
	inline void NoticeDamage(FishBots::Bot& Bot, float Time)
	{
		float Health = FishBots::Brain::HealthAndShield(Bot.Pawn);

		if (Health < Bot.Mind.LastHealthAndShield - 0.5f && !FishBots::IsInStorm(Bot.Pawn->GetActorLocation()))
		{
			if (auto Attacker = FishBots::Brain::GuessAttacker(&Bot); Attacker && Attacker != Bot.Pawn)
			{
				auto Where = Attacker->GetActorLocation();
				FishBots::SetLastAttacker(&Bot, Attacker);
				FishBots::SetLastEnemy(&Bot, Attacker);
				Bot.Mind.LastDamagedTime = Bot.Mind.LastEnemySeenTime = Time;
				Bot.Mind.LastEnemyX = Where.X;
				Bot.Mind.LastEnemyY = Where.Y;
				Bot.Mind.LastEnemyZ = Where.Z;
			}
		}

		Bot.Mind.LastHealthAndShield = Health;
	}

	inline void Think(FGuard& Guard, float Time)
	{
		static FLogBudget Budget{ 20 };
		auto& Bot = Guard.Bot;
		auto Controller = (AController*)((APawn*)Bot.Pawn)->GetController();

		if (!Controller || !Bot.PlayerState || !FishBots::Native::IsAIController(Controller))
			return;

		Bot.Controller = Controller;
		Bot.ControllerIndex = Controller->InternalIndex;
		FishBots::ForgetFreedRefs(&Bot);

		if (Time >= Bot.NextThinkTime)
			NoticeDamage(Bot, Time);

		if (Bot.State != FishBots::EBotState::Fighting && Time >= Bot.NextThinkTime)
		{
			Bot.NextThinkTime = Time + FishBots::SkillRandom(0.25f, 0.35f); // not all of them in the same frame
			FishBots::Brain::EquipForRange(&Bot, -1.0, Time);

			if (auto Weapon = Bot.Pawn->GetCurrentWeapon(); Weapon && !HasFireAbility(Weapon))
				RepairGun(Guard, Time, "it can't shoot");

			if (auto Target = Bot.bHasWeapon ? FishBots::Brain::FindTarget(&Bot, Time) : nullptr)
			{
				FishBots::SetTarget(&Bot, Target);
				Bot.TargetSpottedTime = Time;
				Bot.State = FishBots::EBotState::Fighting;

				if (!Guard.bOurs)
				{
					SetOwnAI(Guard, false);

					if (Budget.Take())
					{
						auto Weapon = Bot.Pawn->GetCurrentWeapon();
						LOG_INFO(LogDev, "Guards: {} fights {} at {:.0f} with {}.", Bot.Pawn->GetName(), Target->GetName(),
							FishBots::Dist3D(Bot.Pawn->GetActorLocation(), Target->GetActorLocation()), Weapon ? Weapon->GetName() : "nothing in hand");
					}
				}
			}
		}

		if (Bot.State == FishBots::EBotState::Fighting)
		{
			Guard.LastFight = Time;

			if (Guard.HitChance > 0.f && Bot.Target)
			{
				// The aiming code has its own, much flatter curve for everybody who isn't a match bot; swap it for theirs.
				double Distance = FishBots::Dist3D(Bot.Pawn->GetActorLocation(), Bot.Target->GetActorLocation());
				float Flat = FishBots::Lerp(1.2f, 0.5f, (float)(std::clamp)((Distance - 500.0) / 6000.0, 0.0, 1.0));
				Bot.Mind.Skill.HitChance = Guard.HitChance * FishBots::DistanceFactor(Distance, false) / Flat;

				if (Guard.LoggedTarget != Bot.Target)
				{
					static FLogBudget Targets{ 40 };
					Guard.LoggedTarget = Bot.Target;

					if (Targets.Take())
						LOG_INFO(LogDev, "Guards: {} aims at {} at {:.0f}, {:.0f}% of its shots on target.", Bot.Pawn->GetName(), Bot.Target->GetName(), Distance,
							Guard.HitChance * FishBots::DistanceFactor(Distance, false) * 100.f);
				}
			}

			FishBots::Brain::ThinkCombat(&Bot, Time);

			// The trigger is only pulled once, so let go of it when nothing comes out, and it's pulled again. (Only the ask starts the clock.)
			if (Bot.bFiring && Time - Bot.Mind.TriggerSince > 0.5f && Time >= Guard.NextLook)
			{
				auto Weapon = Bot.Pawn->GetCurrentWeapon();
				Guard.NextLook = Time + 0.5f;

				if (Weapon && Time - FishBots::Native::LastFireTime(Weapon) > 1.5f)
				{
					FishBots::Native::CanFire(Weapon);
					FishBots::StopFiring(&Bot);

					if (!HasFireAbility(Weapon) || !Guard.bShot && ++Guard.Misfires >= 3)
					{
						Guard.Misfires = 0;
						RepairGun(Guard, Time, HasFireAbility(Weapon) ? "nothing comes out" : "it can't shoot");
					}
				}
			}

			if (Bot.bFiring && !Guard.bShot)
			{
				auto Weapon = Bot.Pawn->GetCurrentWeapon();
				float Fired = Weapon ? FishBots::Native::LastFireTime(Weapon) : 0.f;

				if (Fired > 0.f)
				{
					Guard.bShot = true;

					if (Budget.Take())
						LOG_INFO(LogDev, "Guards: {} shoots ({:.1f} s ago, now {:.1f}).", Bot.Pawn->GetName(), Time - Fired, Time);
				}
			}
		}
		else if (Guard.bOurs)
		{
			FishBots::StopFiring(&Bot);

			if (Time - Guard.LastFight > CalmDown)
			{
				Bot.State = FishBots::EBotState::Roaming;
				SetOwnAI(Guard, true);

				if (Budget.Take())
					LOG_INFO(LogDev, "Guards: {} is back on its round.", Bot.Pawn->GetName());
			}
		}

		FishBots::Brain::TickScope(&Bot, Time);
	}

	inline void TickUnguarded()
	{
		HookCanFire();
		auto Now = GetTickCount64();
		float Time = FishBots::Now();

		for (auto& Npc : NpcLoot26::Npcs)
		{
			if (Npc.DiedAt || !Npc.bArmed || !(Is2800() ? Npc.bPerson : Fights(Npc.Name)) || !NpcLoot26::Same(Npc.Pawn, Npc.Index, Npc.Serial) || Npc.Pawn->IsActorBeingDestroyed()
				|| !NpcLoot26::Same(Npc.Inventory, Npc.InventoryIndex, Npc.InventorySerial) || NpcLoot26::IsDead(Npc.Pawn))
				continue;

			auto& Guard = Guards[Npc.Index];

			if (Guard.Serial != Npc.Serial || Guard.Bot.Pawn != (AFortPlayerPawnAthena*)Npc.Pawn)
			{
				Guard = {};
				Prepare(Guard, Npc);
			}

			Guard.SeenAt = Now;
			Think(Guard, Time);
		}

		std::erase_if(Guards, [&](const auto& Pair) { return Pair.second.SeenAt != Now; });
	}

	// Every frame: aiming and walking go on between decisions.
	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noguardfights") != std::string::npos;
		void* Address = nullptr;

		if (bOff || bFailed || NpcLoot26::bOff || NpcLoot26::Npcs.empty())
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "Guards: caught a crash at exe+0x{:x}, so they don't fight any more this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
