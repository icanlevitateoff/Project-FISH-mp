#pragma once

// 26.x diagnostics for consumables (shield potions, shockwaves, bush bombs): the ability starts on the server and the
// client's target data arrives, but nothing comes of it. Logs the blueprint events each ability runs on the server, and
// whether the target data matches the ability that is waiting for it. Read-only.

#include "reboot.h"
#include "AbilitySystemComponent.h"
#include "FortPawn.h"
#include "bytecodedump26.h"
#include "DataTableFunctionLibrary.h"
#include <map>
#include <vector>
#include <unordered_map>
#include <format>
#include <string>

namespace AbilityTrace26
{
	enum class EKind { None, AbilityEvent, Triggered, TargetData, EndAbility };

	struct FSeen
	{
		EKind Kind = EKind::None;
		int Count = 0;
	};

	inline std::unordered_map<UFunction*, FSeen> Seen;

	inline EKind Classify(UFunction* Function)
	{
		auto Name = Function->GetName();

		if (Name == "ServerSetReplicatedTargetData")
			return EKind::TargetData;

		if (Name == "ServerEndAbility" || Name == "ServerCancelAbility")
			return EKind::EndAbility;

		// A blueprint function's outer is its class: is that a gameplay ability?
		auto Outer = Function->GetOuter();
		static auto ClassClass = FindObject<UClass>(L"/Script/CoreUObject.Class");
		static auto AbilityClass = FindObject<UClass>(L"/Script/GameplayAbilities.GameplayAbility");

		if (!Outer || !ClassClass || !AbilityClass || !Outer->IsA(ClassClass))
			return EKind::None;

		for (auto Class = (UStruct*)Outer; Class; Class = Class->GetSuperStruct())
		{
			if (Class == (UStruct*)AbilityClass)
				return Name.rfind("Triggered_", 0) == 0 ? EKind::Triggered : EKind::AbilityEvent;
		}

		return EKind::None;
	}

	inline int CurrentKey(void* Key)
	{
		static int Offset = FindOffsetStruct("/Script/GameplayAbilities.PredictionKey", "Current", false);
		return Offset == -1 ? -1 : *(int16_t*)(__int64(Key) + Offset);
	}

	// "GA_X_C active 1, instance GA_X_C_12 waiting on key 34"
	inline std::string DescribeSpec(UAbilitySystemComponent* ASC, FGameplayAbilitySpecHandle Handle)
	{
		auto Spec = ASC->FindAbilitySpecFromHandle(Handle);

		if (!Spec)
			return "no such ability on the server";

		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int InstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "NonReplicatedInstances", false);
		static int ReplicatedInstancesOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ReplicatedInstances", false);
		static int KeyOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilityActivationInfo", "PredictionKeyWhenActivated", false);

		auto Ability = Spec->GetAbility();
		auto Result = std::format("{} active {}", Ability ? Ability->GetName() : std::string("null"),
			ActiveCountOffset > 0 ? (int)*(uint8*)(__int64(Spec) + ActiveCountOffset) : -1);

		// 26.30: if this is set, the engine refuses to apply effects without a valid prediction key.
		if (Fortnite_Version == 26.30)
			Result += std::format(", net simulated {}", (int)*(uint8*)(__int64(ASC) + 0x7b8));

		for (int Offset : { InstancesOffset, ReplicatedInstancesOffset })
		{
			if (Offset <= 0)
				continue;

			auto& Instances = *(TArray<UObject*>*)(__int64(Spec) + Offset);

			for (int i = 0; i < Instances.Num() && i < 4; ++i)
			{
				auto Instance = Instances.at(i);
				int InfoOffset = Instance ? Instance->GetOffset("CurrentActivationInfo", false) : -1;

				if (InfoOffset != -1 && KeyOffset != -1)
					Result += std::format(", instance {} waiting on key {}", Instance->GetName(), CurrentKey((uint8*)Instance + InfoOffset + KeyOffset));
			}
		}

		return Result;
	}

	inline FGameplayAbilitySpecHandle ReadHandle(const char* Param, const char* Function, void* Parameters)
	{
		FGameplayAbilitySpecHandle Handle;
		int Offset = FindOffsetStruct(std::string("/Script/GameplayAbilities.AbilitySystemComponent.") + Function, Param, false);
		Handle.Handle = Offset == -1 ? 0 : *(int*)(__int64(Parameters) + Offset);
		return Handle;
	}

	// ---- Potions and meds -----------------------------------------------------------------------------------------
	// On 26.30 the ability runs to its "Triggered" event and uses up the item, but the heal never lands. If an ability
	// we know used an item and nothing changed shortly after, give the heal here.

	inline int ItemsRemoved = 0; // counted by RemoveInventoryItemHook

	struct FHeal
	{
		std::string Ability;
		float Health = 0.f, HealthCap = 0.f, Shield = 0.f, ShieldCap = 0.f;
	};

	template <typename T>
	inline T ReadProp(UObject* Object, const char* Name, T Default)
	{
		int Offset = Object->GetOffset(Name, false);
		return Offset == -1 ? Default : *(T*)(__int64(Object) + Offset);
	}

	// What the game's own potion and med blueprint (GA_Athena_MedConsumable_Parent) would give: each amount is a curve
	// row, capped at a fraction of the pawn's maximum. Also logs what the blueprint itself worked out, to find why its
	// effect changes nothing.
	inline bool ReadHeal(UObject* Ability, AFortPawn* Pawn, FHeal* Out)
	{
		int ShieldRow = Ability->GetOffset("Row_ShieldAmount", false), ShieldCapRow = Ability->GetOffset("Row_ShieldCap", false);
		int HealthRow = Ability->GetOffset("Row_HealthAmount", false), HealthCapRow = Ability->GetOffset("Row_HealthCap", false);

		if (ShieldRow == -1 || ShieldCapRow == -1 || HealthRow == -1 || HealthCapRow == -1)
			return false;

		auto Max = [Pawn](const wchar_t* Path) {
			auto Fn = FindObject<UFunction>(Path);
			float Value = 0.f;

			if (Fn)
				Pawn->ProcessEvent(Fn, &Value);

			return Value > 0.f ? Value : 100.f;
		};

		float MaxHealth = Max(L"/Script/FortniteGame.FortPawn.GetMaxHealth"), MaxShield = Max(L"/Script/FortniteGame.FortPawn.GetMaxShield");
		bool bFound[4] = {};
		float ShieldAmount = UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)Ability + ShieldRow, &bFound[0]);
		float ShieldCap = UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)Ability + ShieldCapRow, &bFound[1]);
		float HealthAmount = UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)Ability + HealthRow, &bFound[2]);
		float HealthCap = UDataTableFunctionLibrary::EvaluateScalableFloat((uint8*)Ability + HealthCapRow, &bFound[3]);
		bool bShields = ReadProp<bool>(Ability, "HealsShields", false), bHealth = ReadProp<bool>(Ability, "HealsHealth", false);
		bool bHasShieldCap = ReadProp<bool>(Ability, "HasShieldCap", false), bHasHealthCap = ReadProp<bool>(Ability, "HasHealthCap", false);
		auto Effect = ReadProp<UObject*>(Ability, "GE_EffectToApply", nullptr);

		LOG_INFO(LogAbilities, "Heal numbers: {}: the blueprint worked out shield {:.1f}, health {:.1f}, effect {}, effect handle {}.", Ability->GetName(),
			ReadProp<double>(Ability, "ShieldHealAmount", -1.0), ReadProp<double>(Ability, "HealthHealAmount", -1.0), Effect ? Effect->GetName() : "none",
			ReadProp<int>(Ability, "Handle_AppliedGE", -2));
		LOG_INFO(LogAbilities, "Heal numbers: shield {} rows {:.1f} cap {:.2f} (found {} {}), health {} rows {:.1f} cap {:.2f} (found {} {}), max health {:.0f}, max shield {:.0f}.",
			bShields, ShieldAmount, ShieldCap, bFound[0], bFound[1], bHealth, HealthAmount, HealthCap, bFound[2], bFound[3], MaxHealth, MaxShield);

		Out->Ability = Ability->GetName();

		if (bShields)
		{
			Out->Shield = ShieldAmount;
			Out->ShieldCap = bHasShieldCap ? ShieldCap * MaxShield : MaxShield;
		}

		if (bHealth)
		{
			Out->Health = HealthAmount;
			Out->HealthCap = bHasHealthCap ? HealthCap * MaxHealth : MaxHealth;
		}

		return (Out->Shield > 0.f && Out->ShieldCap > 0.f) || (Out->Health > 0.f && Out->HealthCap > 0.f);
	}

	inline const FHeal* FindHeal(const std::string& AbilityName)
	{
		static const FHeal Heals[] = {
			{ "GA_Athena_ShieldSmall", 0, 0, 25, 50 },
			{ "GA_Athena_Shields", 0, 0, 50, 100 },
			{ "GA_Athena_Medkit", 100, 100, 0, 0 },
			{ "GA_Athena_Bandage", 15, 75, 0, 0 },
		};

		for (auto& Heal : Heals)
		{
			if (AbilityName.rfind(Heal.Ability, 0) == 0) // used when the rows can't be read
				return &Heal;
		}

		return nullptr;
	}

	struct FPendingHeal
	{
		AFortPawn* Pawn;
		int32 Index;
		FHeal Heal;
		float Health, Shield; // before
		ULONGLONG Due;
	};

	inline std::vector<FPendingHeal> PendingHeals;
	inline AFortPawn* TriggeredPawn = nullptr;
	inline float TriggeredHealth = 0.f, TriggeredShield = 0.f;
	inline int TriggeredItemsRemoved = 0;

	inline AFortPawn* GetAvatar(UObject* Ability)
	{
		static auto Fn = FindObject<UFunction>(L"/Script/GameplayAbilities.GameplayAbility.GetAvatarActorFromActorInfo");
		UObject* Avatar = nullptr;

		if (Fn)
			Ability->ProcessEvent(Fn, &Avatar);

		return Avatar ? Cast<AFortPawn>(Avatar) : nullptr;
	}

	inline void BeforeTriggered(UObject* Ability)
	{
		TriggeredPawn = GetAvatar(Ability);
		TriggeredHealth = TriggeredPawn ? TriggeredPawn->GetHealth() : 0.f;
		TriggeredShield = TriggeredPawn ? TriggeredPawn->GetShield() : 0.f;
		TriggeredItemsRemoved = ItemsRemoved;
	}

	inline void AfterTriggered(UObject* Ability)
	{
		BytecodeDump26::DumpClass(Ability);

		if (!TriggeredPawn || ItemsRemoved == TriggeredItemsRemoved)
			return;

		FHeal Heal;
		bool bKnown = ReadHeal(Ability, TriggeredPawn, &Heal);

		if (auto Listed = bKnown ? nullptr : FindHeal(Ability->GetName()))
		{
			Heal = *Listed;
			bKnown = true;
		}

		if (bKnown)
			PendingHeals.push_back({ TriggeredPawn, TriggeredPawn->InternalIndex, Heal, TriggeredHealth, TriggeredShield, GetTickCount64() + 250 });
		else
			LOG_INFO(LogAbilities, "Heal: {} used an item, but we have no heal amount for it.", Ability->GetName());
	}

	inline void (*OnAbilityEvent)(UObject* Ability, UFunction* Event) = nullptr; // ram26.h

	// A slice eaten straight from a pizza box runs its own ability, which uses up no item, and its heal never lands either.
	// Give what a slice from the inventory gives (GA_Athena_PizzaSlice).
	inline void WatchPizza(UObject* Ability, const std::string& Event, void* Parameters)
	{
		struct FEating { AFortPawn* Pawn; float Health, Shield; ULONGLONG Since; };
		static std::map<UObject*, FEating> Eating;

		if (Event == "K2_ActivateAbility" || Event == "K2_ActivateAbilityFromEvent")
		{
			if (auto Pawn = GetAvatar(Ability))
				Eating[Ability] = { Pawn, Pawn->GetHealth(), Pawn->GetShield(), GetTickCount64() };

			return;
		}

		auto Found = Eating.find(Ability);

		if (Event != "K2_OnEndAbility" || Found == Eating.end())
			return;

		auto Start = Found->second;
		Eating.erase(Found);
		bool bCancelled = Parameters && *(bool*)Parameters;
		auto Took = GetTickCount64() - Start.Since;

		if (bCancelled || Took < 500 || GetAvatar(Ability) != Start.Pawn)
		{
			LOG_INFO(LogAbilities, "Heal: eating from the pizza box stopped after {} ms, cancelled {}.", Took, bCancelled);
			return;
		}

		auto Slice = FindObject(L"/FlipperGameplay/Items/PizzaParty/GA_Athena_PizzaSlice.Default__GA_Athena_PizzaSlice_C");
		FHeal Heal;

		if (!Slice || !ReadHeal(Slice, Start.Pawn, &Heal))
			Heal = { "", 0, 0, 30, 100 };

		Heal.Ability = "A slice from the pizza box";
		PendingHeals.push_back({ Start.Pawn, Start.Pawn->InternalIndex, Heal, Start.Health, Start.Shield, GetTickCount64() + 250 });
	}

	// Called every server tick.
	inline void TickHeals()
	{
		auto NowMs = GetTickCount64();

		for (size_t i = 0; i < PendingHeals.size();)
		{
			if (NowMs < PendingHeals[i].Due)
			{
				++i;
				continue;
			}

			auto Pending = PendingHeals[i];
			PendingHeals.erase(PendingHeals.begin() + i);

			if (GetObjectByIndex(Pending.Index) != Pending.Pawn) // died and removed
				continue;

			float Health = Pending.Pawn->GetHealth(), Shield = Pending.Pawn->GetShield();

			if (Health <= 0.f)
				continue;

			if (Health > Pending.Health || Shield > Pending.Shield)
			{
				LOG_INFO(LogAbilities, "Heal: {} healed by the game itself.", Pending.Heal.Ability);
				continue;
			}

			auto& Heal = Pending.Heal;

			// Never lower what the player already has above the item's cap.
			if (Heal.Health > 0.f && Health < Heal.HealthCap)
				Pending.Pawn->SetHealth((std::min)(Health + Heal.Health, Heal.HealthCap));

			if (Heal.Shield > 0.f && Shield < Heal.ShieldCap)
				Pending.Pawn->SetShield((std::min)(Shield + Heal.Shield, Heal.ShieldCap));

			LOG_INFO(LogAbilities, "Heal: {} gave nothing, so we did: health {:.0f} -> {:.0f}, shield {:.0f} -> {:.0f}.", Heal.Ability,
				Health, Pending.Pawn->GetHealth(), Shield, Pending.Pawn->GetShield());
		}
	}

	inline bool IsPizzaBox(UObject* Ability)
	{
		static std::unordered_map<UObject*, bool> Classes;
		auto [It, bNew] = Classes.try_emplace((UObject*)Ability->ClassPrivate);

		if (bNew)
			It->second = It->first->GetName().find("PizzaParty_Consume") != std::string::npos;

		return It->second;
	}

	// Where in the exe we were called from, nearest first.
	inline std::string GetCallers()
	{
		void* Frames[24]{};
		int Count = CaptureStackBackTrace(1, 24, Frames, nullptr);
		auto Base = __int64(GetModuleHandleW(0));
		std::string Result;

		for (int i = 0; i < Count; ++i)
		{
			auto Offset = __int64(Frames[i]) - Base;

			if (Offset > 0 && Offset < 0x20000000)
				Result += std::format("{}{:x}", Result.empty() ? "" : " ", Offset);
		}

		return Result;
	}

	// 22.40: the server ended every pickaxe swing while it was starting it, so nothing waited for the hit. Shows who ended it.
	inline void WatchSwing(UObject* Ability, const std::string& Event)
	{
		static std::unordered_map<UObject*, bool> Classes;
		auto [It, bNew] = Classes.try_emplace((UObject*)Ability->ClassPrivate);

		if (bNew)
			It->second = It->first->GetName().find("Melee_ImpactCombo") != std::string::npos;

		if (!It->second || (Event != "K2_OnEndAbility" && Event != "K2_ActivateAbility"))
			return;

		static int Bots = 0, Players = 0;
		auto Pawn = GetAvatar(Ability);
		static auto PlayerClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerController");
		auto Controller = Pawn ? (UObject*)Pawn->GetController() : nullptr;
		bool bPlayer = Controller && PlayerClass && Controller->IsA(PlayerClass);

		if ((bPlayer ? Players : Bots)++ >= (bPlayer ? 40 : 6))
			return;

		LOG_INFO(LogAbilities, "Swing: {} of {} ({}), called from {}.", Event, Pawn ? Pawn->GetName() : "nobody", bPlayer ? "player" : "bot", GetCallers());
	}

	// Returns true if After should run once the function has.
	inline bool Before(UObject* Object, UFunction* Function, void* Parameters)
	{
		auto It = Seen.find(Function);

		if (It == Seen.end())
			It = Seen.emplace(Function, FSeen{ Classify(Function) }).first;

		auto& Entry = It->second;

		if (Entry.Kind == EKind::None)
			return false;

		if (Entry.Kind == EKind::AbilityEvent || Entry.Kind == EKind::Triggered)
		{
			// Count per ability class: bots use the same parent functions and would use up the limit for everyone.
			static std::map<std::pair<UFunction*, UObject*>, int> Counts;

			if (Counts[{ Function, (UObject*)Object->ClassPrivate }]++ < 12)
				LOG_INFO(LogAbilities, "AbilityEvent: {} on {}", Function->GetName(), Object->GetName());

			if (OnAbilityEvent)
				OnAbilityEvent(Object, Function);

			if (Entry.Kind == EKind::AbilityEvent)
				WatchSwing(Object, Function->GetName());

			if (static bool bDumped = false; !bDumped && Object->GetName().contains("ThermalTaffy_PostProcess"))
			{
				bDumped = true;
				BytecodeDump26::DumpClass(Object, true); // how its look should end
			}

			if (Entry.Kind == EKind::Triggered)
				BeforeTriggered(Object);
			else if (IsPizzaBox(Object))
				WatchPizza(Object, Function->GetName(), Parameters);

			return Entry.Kind == EKind::Triggered;
		}

		if (!Parameters || Entry.Count++ >= 150)
			return false;

		auto ASC = (UAbilitySystemComponent*)Object;

		if (Entry.Kind == EKind::EndAbility)
		{
			LOG_INFO(LogAbilities, "{}: {}", Function->GetName(), DescribeSpec(ASC,
				Function->GetName() == "ServerEndAbility" ? ReadHandle("AbilityToEnd", "ServerEndAbility", Parameters) : ReadHandle("AbilityToCancel", "ServerCancelAbility", Parameters)));
			return false;
		}

		static const std::string Path = "/Script/GameplayAbilities.AbilitySystemComponent.ServerSetReplicatedTargetData";
		static int OriginalKeyOffset = FindOffsetStruct(Path, "AbilityOriginalPredictionKey", false);
		static int DataOffset = FindOffsetStruct(Path, "ReplicatedTargetDataHandle", false);

		// FGameplayAbilityTargetDataHandle on UE5: a uint8 id, then a TArray of shared pointers with room for one inline
		// (0x8), its heap pointer (0x18) and its count (0x20).
		int DataCount = DataOffset == -1 ? -1 : *(int*)(__int64(Parameters) + DataOffset + 0x20);

		LOG_INFO(LogAbilities, "TargetData: key {}, {} entries, for {}", OriginalKeyOffset == -1 ? -1 : CurrentKey((uint8*)Parameters + OriginalKeyOffset),
			DataCount, DescribeSpec(ASC, ReadHandle("AbilityHandle", "ServerSetReplicatedTargetData", Parameters)));
		return true;
	}

	inline void After(UObject* Object, UFunction* Function, void* Parameters)
	{
		auto It = Seen.find(Function);

		if (It != Seen.end() && It->second.Kind == EKind::Triggered)
		{
			AfterTriggered(Object);
			return;
		}

		LOG_INFO(LogAbilities, "TargetData handled: {}", DescribeSpec((UAbilitySystemComponent*)Object, ReadHandle("AbilityHandle", "ServerSetReplicatedTargetData", Parameters)));
	}

	// 26.30: UFortConsumableItemDefinition::ConsumeItem(const FGameplayEventData&), called by potion blueprints. It
	// removes the item from the target's controller first, then applies the item's effects.
	inline void(__fastcall* ConsumeItemOriginal)(UObject* ItemDefinition, uint8* EventData) = nullptr;

	inline void __fastcall ConsumeItemHook(UObject* ItemDefinition, uint8* EventData)
	{
		auto Target = EventData ? *(UObject**)(EventData + 0x10) : nullptr;
		LOG_INFO(LogAbilities, "ConsumeItem: {} on {}", ItemDefinition ? ItemDefinition->GetName() : "null", Target ? Target->GetName() : "no target (does nothing)");
		ConsumeItemOriginal(ItemDefinition, EventData);
	}

	// 26.30: that task starts. It quietly doesn't wait for the hit when its ability system isn't there (a weak pointer), and then the
	// pickaxe hits nothing (d43104c to 1bd0d9f). Puts a lost pointer back, and says why if it still doesn't wait.
	inline void(__fastcall* MontageWaitActivateOriginal)(UObject* Task) = nullptr;

	inline UObject* GetWeak(void* Pointer)
	{
		int Index = ((int*)Pointer)[0], Serial = ((int*)Pointer)[1];
		auto Item = Index > 0 && Serial ? GetItemByIndex(Index) : nullptr;
		return Item && Item->SerialNumber == Serial ? (UObject*)Item->Object : nullptr;
	}

	inline void __fastcall MontageWaitActivateHook(UObject* Task)
	{
		static int Logged = 0;
		auto Raw = (uint8*)Task;
		auto Ability = *(UObject**)(Raw + 0x60);

		if (Ability && !GetWeak(Raw + 0x68))
		{
			static auto GetFn = FindObject<UFunction>(L"/Script/GameplayAbilities.GameplayAbility.GetAbilitySystemComponentFromActorInfo");
			UObject* ASC = nullptr;

			if (GetFn)
				Ability->ProcessEvent(GetFn, &ASC);

			auto Item = ASC ? GetItemByIndex(ASC->InternalIndex) : nullptr;

			if (Item && Item->SerialNumber)
			{
				((int*)(Raw + 0x68))[0] = ASC->InternalIndex;
				((int*)(Raw + 0x68))[1] = Item->SerialNumber;
			}

			if (Logged++ < 40)
				LOG_WARN(LogAbilities, "MontageWaitTarget: {} had lost its ability system, {}.", Ability->GetName(), GetWeak(Raw + 0x68) ? "put back" : "and it isn't known");
		}

		MontageWaitActivateOriginal(Task);

		if (!*(uint64*)(Raw + 0x108) && Logged++ < 40)
			LOG_WARN(LogAbilities, "MontageWaitTarget: {} doesn't wait for its hit: ability {}, ability system {}, montage {}.", Task->GetName(), Ability ? Ability->GetName() : "none",
				GetWeak(Raw + 0x68) ? "there" : "missing", *(UObject**)(Raw + 0xA8) ? (*(UObject**)(Raw + 0xA8))->GetName() : "none");
	}

	// 26.30: FortAbilityTask_PlayMontageWaitTarget got the client's target data. The arguments are only passed through.
	inline void(__fastcall* MontageTargetDataOriginal)(UObject* Task, void* Data, void* Tag, void* Unused) = nullptr;

	inline void __fastcall MontageTargetDataHook(UObject* Task, void* Data, void* Tag, void* Unused)
	{
		LOG_INFO(LogAbilities, "MontageWaitTarget got target data: {}", Task ? Task->GetName() : "null");
		MontageTargetDataOriginal(Task, Data, Tag, Unused);
	}

	// What a throw really spawned. The engine only logs some of these.
	inline void(*OnProjectile)(AActor* Projectile) = nullptr; // Set by aircraft26.h, for kill credit.
	inline void(*OnProjectileHit)(AActor* Projectile, UFunction* Function, void* Parameters) = nullptr; // The same, called by die.h.
	inline void(*OnModPurchase)(UObject* Part, void* Parameters, bool bRemove) = nullptr; // Set by modbench28.h, called by die.h.
	inline void(*SpawnProjectileOriginal)(UObject* Context, FFrame* Stack, void* Ret) = nullptr;

	inline void SpawnProjectileHook(UObject* Context, FFrame* Stack, void* Ret)
	{
		auto Caller = Stack ? Stack->Object : nullptr;
		SpawnProjectileOriginal(Context, Stack, Ret);

		if (auto Spawned = Ret ? *(AActor**)Ret : nullptr; Spawned && OnProjectile)
			OnProjectile(Spawned);

		static int Logged = 0;

		if (Logged++ < 100)
		{
			auto Projectile = Ret ? *(AActor**)Ret : nullptr;

			if (Projectile)
			{
				auto Location = Projectile->GetActorLocation();
				LOG_INFO(LogAbilities, "Projectile: {} spawned {} at {:.0f} {:.0f} {:.0f}.", Caller ? Caller->GetName() : "?", Projectile->GetName(), (double)Location.X, (double)Location.Y, (double)Location.Z);
			}
			else
				LOG_WARN(LogAbilities, "Projectile: {} asked for one and got nothing.", Caller ? Caller->GetName() : "?");
		}
	}
}
