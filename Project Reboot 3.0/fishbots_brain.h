#pragma once

// FishBots brain: the decision making that makes bots play like the official matchmaking bots (and, with the
// Smart setting, like strong players).
//
// Included from fishbots.h after the bot struct, the movement helpers and StopFiring, so everything here can use
// them. All numbers come from the bot's skill profile (fishbots_skill.h).
//
// What it adds on top of the basic state machine:
//   * Perception: a view cone and sight range, hearing for enemies close by, and memory of where an enemy was last
//     seen. Bots that get shot turn to face whoever shot them.
//   * Aim: the view turns at a limited speed, the first shots at a new target are less accurate and tighten as the
//     bot settles, moving targets are harder to hit, strong bots aim at the head more often and lead slow projectiles.
//   * Weapons: picks the right weapon for the range (shotgun close, SMG or AR mid, sniper far) and fires each kind
//     the way people do (taps, bursts, single sniper shots once the aim is steady).
//   * Fight movement: holds the ideal range for the weapon, strafes, jumps, pushes or holds the last known position.
//   * Survival: heals and shields when it's safe, puts up a wall when shot, strong bots ramp rush.
//   * Materials: bots collect wood over time while they move around, standing in for harvesting.
//   * Storm: rotates earlier and deeper the better the bot is.
//   * Drops: better bots avoid the chests most other bots are heading for.

#include "fishbots.h"
#include "FortKismetLibrary.h"
#include "BuildingSMActor.h"
#include "addresses.h"

#include <unordered_map>
#include <climits>
#include <cctype>

namespace FishBots
{
	namespace Brain
	{
		// Tunable without a rebuild through "cheat bots grid <x> <y> <z>" so the build grid can be matched in game.
		inline float GridSize = 512.f;
		inline float FloorHeight = 384.f;
		inline float WallEdgeOffset = 256.f; // Distance from the centre of a grid cell to its wall.

		inline double Clamp01(double V) { return V < 0 ? 0 : (V > 1 ? 1 : V); }

		inline float NormalizeAngle(float A)
		{
			while (A > 180.f) A -= 360.f;
			while (A < -180.f) A += 360.f;
			return A;
		}

		inline FVector GetVelocity(AActor* Actor)
		{
			static FnCall Call("/Script/Engine.Actor.GetVelocity");

			if (!Call.IsValid() || !Actor)
				return FVector();

			Call.Reset().Call(Actor);
			return Call.Get<FVector>("ReturnValue");
		}

		inline FRotator GetControlRotation(AController* Controller)
		{
			static FnCall Call("/Script/Engine.Controller.GetControlRotation");

			if (!Call.IsValid() || !Controller)
				return FRotator();

			Call.Reset().Call(Controller);
			return Call.Get<FRotator>("ReturnValue");
		}

		inline float HealthAndShield(AFortPawn* Pawn)
		{
			return Pawn ? Pawn->GetHealth() + Pawn->GetShield() : 0.f;
		}

		// ---------------------------------------------------------------- Skill

		inline void AssignSkill(Bot* B)
		{
			B->Mind = BotMind{};
			B->Mind.Skill = RollSkill(Accuracy, ReactionTime);
			B->Mind.LastHealthAndShield = HealthAndShield(B->Pawn);

			if (bDebugLog)
				LOG_INFO(LogBots, "FishBots: {} skill {:.2f} ({}).", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "bot", B->Mind.Skill.Level, IntelligenceName(Intelligence));
		}

		// ---------------------------------------------------------------- Weapons

		enum class EWeaponRole : uint8
		{
			None,
			Melee,
			Shotgun,
			SMG,
			Pistol,
			Rifle,
			Sniper,
			Explosive,
			Heal,
			Other,
		};

		enum class EHealKind : uint8
		{
			None,
			Bandage,    // +15 health up to 75.
			Medkit,     // Full health.
			MiniShield, // +25 shield up to 50.
			BigShield,  // +50 shield.
			Slurp,      // +75 health then shield (applied at once here).
			ChugJug,    // Full health and shield.
			Fish,       // +40 health (flopper and friends).
		};

		struct ItemInfo
		{
			EWeaponRole Role = EWeaponRole::None;
			EHealKind Heal = EHealKind::None;
			int Rarity = 0; // 0 common .. 5 mythic.
		};

		inline bool Has(const std::string& Haystack, const char* Needle) { return Haystack.find(Needle) != std::string::npos; }

		inline ItemInfo Classify(UFortItemDefinition* Def)
		{
			static std::unordered_map<UFortItemDefinition*, ItemInfo> Cache;

			if (!Def)
				return {};

			if (auto It = Cache.find(Def); It != Cache.end())
				return It->second;

			std::string Name = Def->GetName();
			std::transform(Name.begin(), Name.end(), Name.begin(), [](unsigned char C) { return (char)std::tolower(C); });

			ItemInfo Info;

			// Heals first: some of them are weapon definitions too.
			if (Has(Name, "chugsplash") || Has(Name, "splash")) Info.Heal = EHealKind::None;
			else if (Has(Name, "supermedkit") || Has(Name, "chugjug")) Info.Heal = EHealKind::ChugJug;
			else if (Has(Name, "medkit")) Info.Heal = EHealKind::Medkit;
			else if (Has(Name, "bandage")) Info.Heal = EHealKind::Bandage;
			else if (Has(Name, "shieldsmall") || Has(Name, "minishield")) Info.Heal = EHealKind::MiniShield;
			else if (Has(Name, "athena_shields") || Has(Name, "shieldpotion") || Has(Name, "bigshield")) Info.Heal = EHealKind::BigShield;
			else if (Has(Name, "purplestuff") || Has(Name, "slurp")) Info.Heal = EHealKind::Slurp;
			else if (Has(Name, "flopper") || Has(Name, "athena_fish") || Has(Name, "smallfry")) Info.Heal = EHealKind::Fish;

			if (Info.Heal != EHealKind::None)
				Info.Role = EWeaponRole::Heal;
			else if (Has(Name, "buildingitemdata") || Has(Name, "edittool") || Has(Name, "trap") || Has(Name, "defaultbuilding"))
				Info.Role = EWeaponRole::None; // Building pieces and the edit tool are weapon definitions too.
			else if (Has(Name, "pickaxe") || Has(Name, "melee") || Has(Name, "harvest"))
				Info.Role = EWeaponRole::Melee;
			else if (Has(Name, "shotgun"))
				Info.Role = EWeaponRole::Shotgun;
			else if (Has(Name, "sniper") || Has(Name, "dmr") || Has(Name, "huntingrifle") || Has(Name, "hunting"))
				Info.Role = EWeaponRole::Sniper;
			else if (Has(Name, "smg") || Has(Name, "minigun") || Has(Name, "lmg"))
				Info.Role = EWeaponRole::SMG;
			else if (Has(Name, "pistol") || Has(Name, "revolver") || Has(Name, "handcannon"))
				Info.Role = EWeaponRole::Pistol;
			else if (Has(Name, "assault") || Has(Name, "_ar_") || Has(Name, "rifle") || Has(Name, "burst"))
				Info.Role = EWeaponRole::Rifle;
			else if (Has(Name, "launcher") || Has(Name, "rocket") || Has(Name, "grenade") || Has(Name, "rpg"))
				Info.Role = EWeaponRole::Explosive;
			else
				Info.Role = EWeaponRole::Other;

			// Only ranged weapons are guns, whatever they're called: smart building pieces, tools and traps aren't.
			static auto RangedClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponRangedItemDefinition");

			if (Info.Role != EWeaponRole::Heal && Info.Role != EWeaponRole::Melee && RangedClass && !Def->IsA(RangedClass))
				Info.Role = EWeaponRole::None;

			// Items that are "fired" without hurting anyone (Heal Spray, Witch Broom). Names we don't know only count as a
			// gun when they use ammo.
			if (Has(Name, "healspray") || Has(Name, "heal_spray") || Has(Name, "broom"))
				Info.Role = EWeaponRole::None;
			else if (Info.Role == EWeaponRole::Other && !((UFortWeaponItemDefinition*)Def)->GetAmmoData())
				Info.Role = EWeaponRole::None;

			// Rarity from the usual name tokens (WID_Assault_Auto_Athena_R_Ore_T03 and friends). On 26.x they can be at the end.
			Name += "_";
			if (Has(Name, "_ur_") || Has(Name, "mythic") || Has(Name, "boss") || Name.ends_with("_x_")) Info.Rarity = 5; // _X: exotic, like WID_Athena_SMG_Slap_X.
			else if (Has(Name, "_sr_")) Info.Rarity = 4;
			else if (Has(Name, "_vr_")) Info.Rarity = 3;
			else if (Has(Name, "_r_")) Info.Rarity = 2;
			else if (Has(Name, "_uc_")) Info.Rarity = 1;

			Cache[Def] = Info;
			return Info;
		}

		inline bool IsGun(UFortItemDefinition* Def)
		{
			auto Role = Classify(Def).Role;
			return Role != EWeaponRole::None && Role != EWeaponRole::Melee && Role != EWeaponRole::Heal;
		}

		// Only the usual kinds of guns. Food, turrets, molotovs and other grenades are "ranged weapons" to the game too, and
		// bots took coconuts and sentry turrets to fight with.
		inline bool IsRealGun(UFortItemDefinition* Def)
		{
			auto Role = Classify(Def).Role;

			if (!IsGun(Def) || Role == EWeaponRole::Other)
				return false;

			std::string Name = Def->GetName();
			std::transform(Name.begin(), Name.end(), Name.begin(), [](unsigned char C) { return (char)std::tolower(C); });

			return !Has(Name, "turret") && !Has(Name, "molotov") && (!Has(Name, "grenade") || Has(Name, "launcher"));
		}

		// How good a weapon is at a distance, 0 = useless.
		inline float RangeScore(EWeaponRole Role, double Distance)
		{
			switch (Role)
			{
			case EWeaponRole::Shotgun: return Distance < 700 ? 1.f : (Distance < 1400 ? 0.5f : 0.05f);
			case EWeaponRole::SMG: return Distance < 1800 ? 0.85f : (Distance < 3000 ? 0.45f : 0.15f);
			case EWeaponRole::Pistol: return Distance < 2000 ? 0.6f : 0.25f;
			case EWeaponRole::Rifle: return Distance < 500 ? 0.55f : (Distance < 5500 ? 0.9f : 0.6f);
			case EWeaponRole::Sniper: return Distance > 3500 ? 1.f : (Distance > 1500 ? 0.55f : 0.15f);
			case EWeaponRole::Explosive: return Distance > 800 && Distance < 4500 ? 0.7f : 0.f; // Never point blank.
			case EWeaponRole::Other: return 0.4f;
			default: return 0.f;
			}
		}

		inline EWeaponRole CurrentRole(Bot* B)
		{
			auto Weapon = B->Pawn->GetCurrentWeapon();
			return Weapon ? Classify(Weapon->GetWeaponData()).Role : EWeaponRole::None;
		}

		inline void Equip(Bot* B, UFortItem* Item)
		{
			auto Def = (UFortWeaponItemDefinition*)Item->GetItemEntry()->GetItemDefinition();
			auto Current = B->Pawn->GetCurrentWeapon();

			if (Current && Current->GetWeaponData() == Def)
				return;

			EquipAndLog(B, Def, Item->GetItemEntry()->GetItemGuid());
		}

		// Picks the best weapon for fighting at Distance (a negative distance means "no fight, best all-rounder").
		inline void EquipForRange(Bot* B, double Distance, float Time)
		{
			if (!B->Inventory || Time < B->Mind.NextWeaponSwapTime)
				return;

			static auto WeaponClass = FindObject<UClass>(L"/Script/FortniteGame.FortWeaponItemDefinition");

			const auto& Skill = B->Mind.Skill;
			UFortItem* Best = nullptr;
			UFortItem* Melee = nullptr;
			float BestScore = -1.f;
			auto& Items = B->Inventory->GetItemList().GetItemInstances();

			for (int i = 0; i < Items.Num(); ++i)
			{
				auto Item = Items.at(i);
				auto Def = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;

				if (!Def || !Def->IsA(WeaponClass))
					continue;

				auto Info = Classify(Def);

				if (Info.Role == EWeaponRole::Melee)
				{
					Melee = Item;
					continue;
				}

				if (Info.Role == EWeaponRole::Heal || Info.Role == EWeaponRole::None)
					continue;

				float Score;

				if (Skill.bPicksWeaponForRange)
					Score = RangeScore(Info.Role, Distance < 0 ? 2000 : Distance) + Info.Rarity * 0.06f;
				else
					Score = 0.5f + Info.Rarity * 0.1f; // Weaker bots just hold their best gun.

				if (Score > BestScore)
				{
					BestScore = Score;
					Best = Item;
				}
			}

			B->bHasWeapon = Best != nullptr;
			auto Chosen = Best ? Best : Melee;

			if (!Chosen)
				return;

			auto Current = B->Pawn->GetCurrentWeapon();

			if (Current && Current->GetWeaponData() == Chosen->GetItemEntry()->GetItemDefinition())
				return;

			Equip(B, Chosen);
			// Swapping takes a moment; weaker bots also think longer before swapping again.
			B->Mind.NextWeaponSwapTime = Time + Lerp(1.5f, 0.4f, Skill.Level);
		}

		// ---------------------------------------------------------------- Healing

		inline float HealDuration(EHealKind Kind)
		{
			switch (Kind)
			{
			case EHealKind::Bandage: return 3.5f;
			case EHealKind::Medkit: return 10.f;
			case EHealKind::MiniShield: return 2.f;
			case EHealKind::BigShield: return 5.f;
			case EHealKind::Slurp: return 2.f;
			case EHealKind::ChugJug: return 15.f;
			case EHealKind::Fish: return 1.f;
			default: return 0.f;
			}
		}

		// Is this item worth using right now? Returns how much it would restore.
		inline float HealValue(EHealKind Kind, float Health, float Shield)
		{
			switch (Kind)
			{
			case EHealKind::Bandage: return Health < 75 ? (std::min)(15.f, 75.f - Health) : 0.f;
			case EHealKind::Medkit: return 100.f - Health;
			case EHealKind::MiniShield: return Shield < 50 ? (std::min)(25.f, 50.f - Shield) : 0.f;
			case EHealKind::BigShield: return (std::min)(50.f, 100.f - Shield);
			case EHealKind::Slurp: return (std::min)(75.f, 200.f - Health - Shield);
			case EHealKind::ChugJug: return 200.f - Health - Shield;
			case EHealKind::Fish: return (std::min)(40.f, 100.f - Health);
			default: return 0.f;
			}
		}

		inline void ApplyHeal(AFortPawn* Pawn, EHealKind Kind)
		{
			float Health = Pawn->GetHealth(), Shield = Pawn->GetShield();

			switch (Kind)
			{
			case EHealKind::Bandage: Health = (std::max)(Health, (std::min)(75.f, Health + 15.f)); break;
			case EHealKind::Medkit: Health = 100.f; break;
			case EHealKind::MiniShield: Shield = (std::max)(Shield, (std::min)(50.f, Shield + 25.f)); break;
			case EHealKind::BigShield: Shield = (std::min)(100.f, Shield + 50.f); break;
			case EHealKind::Fish: Health = (std::min)(100.f, Health + 40.f); break;
			case EHealKind::Slurp:
			{
				float ToHealth = (std::min)(75.f, 100.f - Health);
				Health += ToHealth;
				Shield = (std::min)(100.f, Shield + (75.f - ToHealth));
				break;
			}
			case EHealKind::ChugJug: Health = 100.f; Shield = 100.f; break;
			default: return;
			}

			Pawn->SetHealth(Health);
			Pawn->SetMaxShield(100.f);
			Pawn->SetShield(Shield);
		}

		inline bool IsHealing(Bot* B) { return B->Mind.HealingItem != nullptr; }

		inline void CancelHeal(Bot* B)
		{
			SetHealingItem(B, nullptr);
		}

		// Starts using the most useful heal, if the bot is hurt enough. The item is held (so others can see it) and
		// applied when the use time is over; taking damage before then cancels it, like a real player.
		inline bool TryStartHeal(Bot* B, float Time)
		{
			if (!B->Inventory || IsHealing(B))
				return IsHealing(B);

			const auto& Skill = B->Mind.Skill;
			float Health = B->Pawn->GetHealth(), Shield = B->Pawn->GetShield();

			if (Health + Shield >= Skill.HealBelow * 200.f || Time - B->Mind.LastDamagedTime < Skill.HealSafeTime)
				return false;

			UFortItem* Best = nullptr;
			EHealKind BestKind = EHealKind::None;
			float BestScore = 0.f;
			auto& Items = B->Inventory->GetItemList().GetItemInstances();

			for (int i = 0; i < Items.Num(); ++i)
			{
				auto Item = Items.at(i);
				auto Def = Item ? Item->GetItemEntry()->GetItemDefinition() : nullptr;
				auto Info = Classify(Def);

				if (Info.Heal == EHealKind::None)
					continue;

				// Restored per second of use, so quick heals win when they do the job.
				float Value = HealValue(Info.Heal, Health, Shield);
				float Score = Value <= 1.f ? 0.f : Value / (1.f + HealDuration(Info.Heal));

				if (Score > BestScore)
				{
					BestScore = Score;
					Best = Item;
					BestKind = Info.Heal;
				}
			}

			if (!Best)
				return false;

			StopFiring(B);
			Equip(B, Best);
			SetHealingItem(B, Best);
			B->Mind.HealEndTime = Time + HealDuration(BestKind);
			return true;
		}

		// Returns true while the bot is busy healing.
		inline bool TickHeal(Bot* B, float Time)
		{
			auto Item = B->Mind.HealingItem;

			if (!Item)
				return false;

			if (Time - B->Mind.LastDamagedTime < 0.1f)
			{
				CancelHeal(B);
				return false;
			}

			if (Time < B->Mind.HealEndTime)
				return true;

			auto Def = Item->GetItemEntry()->GetItemDefinition();
			auto Kind = Classify(Def).Heal;

			// Make sure the item is still there (it could have been dropped).
			if (B->Inventory->FindItemInstance(Item->GetItemEntry()->GetItemGuid()) == Item)
			{
				ApplyHeal(B->Pawn, Kind);
				bool bShouldUpdate = false;
				B->Inventory->RemoveItem(Item->GetItemEntry()->GetItemGuid(), &bShouldUpdate, 1);

				if (bShouldUpdate)
					B->Inventory->Update();
			}

			SetHealingItem(B, nullptr);
			B->Mind.NextWeaponSwapTime = 0.f;
			EquipForRange(B, -1, Time);
			return false;
		}

		// ---------------------------------------------------------------- Materials and building

		inline UFortItemDefinition* WoodDefinition()
		{
			static UFortItemDefinition* Wood = (UFortItemDefinition*)UFortKismetLibrary::K2_GetResourceItemDefinition(EFortResourceType::Wood);
			return Wood;
		}

		inline int CountWood(Bot* B)
		{
			auto Wood = WoodDefinition();
			auto Item = (Wood && B->Inventory) ? B->Inventory->FindItemInstance(Wood) : nullptr;
			return Item ? Item->GetItemEntry()->GetCount() : 0;
		}

		// Bots don't swing at trees yet; instead they gain wood while they move around, about what a player farms.
		inline void TickMaterials(Bot* B, float Time)
		{
			if (!B->Inventory || B->Mind.Skill.BuildChance <= 0.f)
				return;

			int Cap = (int)Lerp(60.f, 400.f, B->Mind.Skill.Level);
			int Have = CountWood(B);

			if (Have >= Cap || std::rand() % 4 != 0) // Roughly once a second at 4 decisions a second.
				return;

			if (auto Wood = WoodDefinition())
			{
				bool bShouldUpdate = false;
				B->Inventory->AddItem(Wood, &bShouldUpdate, (std::min)(Cap - Have, (int)Lerp(3.f, 8.f, B->Mind.Skill.Level)));

				if (bShouldUpdate)
					B->Inventory->Update();
			}
		}

		inline bool SpendWood(Bot* B, int Amount)
		{
			auto Wood = WoodDefinition();
			auto Item = (Wood && B->Inventory) ? B->Inventory->FindItemInstance(Wood) : nullptr;

			if (!Item || Item->GetItemEntry()->GetCount() < Amount)
				return false;

			bool bShouldUpdate = false;
			B->Inventory->RemoveItem(Item->GetItemEntry()->GetItemGuid(), &bShouldUpdate, Amount);

			if (bShouldUpdate)
				B->Inventory->Update();

			return true;
		}

		enum class EPiece : uint8 { Wall, Ramp, Floor };

		inline UClass* PieceClass(EPiece Piece)
		{
			static UClass* Wall = FindObject<UClass>(L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_Solid.PBWA_W1_Solid_C");
			static UClass* Ramp = FindObject<UClass>(L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_StairW.PBWA_W1_StairW_C");
			static UClass* Floor = FindObject<UClass>(L"/Game/Building/ActorBlueprints/Player/Wood/L1/PBWA_W1_Floor.PBWA_W1_Floor_C");

			switch (Piece)
			{
			case EPiece::Wall: return Wall;
			case EPiece::Ramp: return Ramp;
			default: return Floor;
			}
		}

		// Places a wood piece in the grid cell the bot stands in. Facing is the direction (yaw, snapped to 90) the
		// wall faces or the ramp climbs towards. Returns true if something was built.
		inline bool PlacePiece(AController* Builder, uint8 Team, const FVector& Where, float FacingYaw, EPiece Piece)
		{
			auto Class = PieceClass(Piece);

			if (!Class)
				return false;

			float Snapped = std::round(FacingYaw / 90.f) * 90.f;
			double Rad = Snapped * 3.14159265358979 / 180.0;

			FVector Cell;
			Cell.X = std::floor(Where.X / GridSize) * GridSize + GridSize * 0.5;
			Cell.Y = std::floor(Where.Y / GridSize) * GridSize + GridSize * 0.5;
			Cell.Z = std::floor((Where.Z - 80.0) / FloorHeight) * FloorHeight; // Feet, not capsule centre.

			FVector Location = Cell;
			FRotator Rotation{};
			Rotation.Yaw = Snapped;

			if (Piece == EPiece::Wall)
			{
				Location.X += std::cos(Rad) * WallEdgeOffset;
				Location.Y += std::sin(Rad) * WallEdgeOffset;
			}

			auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

			if (auto Support = GameState ? GameState->GetStructuralSupportSystem() : nullptr)
			{
				if (!Support->IsWorldLocValid(Location))
					return false;
			}

			if (Addresses::CantBuild)
			{
				TArray<ABuildingSMActor*> Existing;
				char Unused;
				static __int64 (*CantBuild)(UObject*, UObject*, FVector, FRotator, char, TArray<ABuildingSMActor*>*, char*) = decltype(CantBuild)(Addresses::CantBuild);
				bool bBlocked = CantBuild(GetWorld(), Class, Location, Rotation, false, &Existing, &Unused);
				Existing.Free();

				if (bBlocked)
					return false;
			}

			FTransform Transform{};
			Transform.Translation = Location;
			Transform.Rotation = Rotation.Quaternion();
			Transform.Scale3D = { 1, 1, 1 };

			auto Actor = GetWorld()->SpawnActor<ABuildingSMActor>(Class, Transform);

			if (!Actor)
				return false;

			Actor->SetPlayerPlaced(true);
			Actor->InitializeBuildingActor(Builder, Actor, true);
			Actor->SetTeam(Team);
			return true;
		}

		inline bool BuildPiece(Bot* B, EPiece Piece, float FacingYaw)
		{
			if (CountWood(B) < 10)
				return false;

			if (!PlacePiece(B->Controller, B->PlayerState->GetTeamIndex(), B->Pawn->GetActorLocation(), FacingYaw, Piece))
				return false;

			SpendWood(B, 10);
			B->Mind.PiecesThisFight++;
			return true;
		}

		// Reacts to being shot: a wall towards the attacker (and, for strong bots, a ramp behind it).
		inline void MaybeBuildCover(Bot* B, const FVector& ThreatLocation, float Time)
		{
			const auto& Skill = B->Mind.Skill;
			int MaxPieces = (int)Lerp(1.f, 8.f, Skill.Level);

			if (Time < B->Mind.NextBuildTime || B->Mind.PiecesThisFight >= MaxPieces || SkillRandom(0.f, 1.f) > Skill.BuildChance)
				return;

			auto Location = B->Pawn->GetActorLocation();
			float Yaw = (float)(std::atan2(ThreatLocation.Y - Location.Y, ThreatLocation.X - Location.X) * 180.0 / 3.14159265358979);

			if (BuildPiece(B, EPiece::Wall, Yaw) && Skill.Level >= 0.6f)
				BuildPiece(B, EPiece::Ramp, Yaw);

			// Weak bots react slowly and rarely build twice in a row.
			B->Mind.NextBuildTime = Time + Lerp(4.f, 0.6f, Skill.Level);
		}

		// Strong bots take height when they push someone above them or out in the open.
		inline void MaybeRampRush(Bot* B, const FVector& TargetLocation, double Distance, float Time)
		{
			const auto& Skill = B->Mind.Skill;

			if (!Skill.bRampRushes || Time < B->Mind.NextBuildTime || Distance < 600 || Distance > 3500)
				return;

			auto Location = B->Pawn->GetActorLocation();

			if (TargetLocation.Z < Location.Z + 150 && SkillRandom(0.f, 1.f) > 0.15f)
				return;

			float Yaw = (float)(std::atan2(TargetLocation.Y - Location.Y, TargetLocation.X - Location.X) * 180.0 / 3.14159265358979);

			if (BuildPiece(B, EPiece::Ramp, Yaw))
				BuildPiece(B, EPiece::Wall, Yaw);

			B->Mind.NextBuildTime = Time + Lerp(2.f, 0.5f, Skill.Level);
		}

		// ---------------------------------------------------------------- Perception

		inline AFortPawn* PawnOfController(AActor* MaybeController)
		{
			auto Controller = (AController*)MaybeController;

			if (!Controller || !Controller->IsValidLowLevel())
				return nullptr;

			return Cast<AFortPawn>(Controller->GetPawn());
		}

		inline AFortPawn* GuessAttacker(Bot* B);

		// Notices damage since the last decision and remembers who did it.
		inline void UpdateDamage(Bot* B, float Time)
		{
			float Current = HealthAndShield(B->Pawn);

			if (Current < B->Mind.LastHealthAndShield - 0.5f)
			{
				B->Mind.LastDamagedTime = Time;

				AFortPawn* Attacker = nullptr;

				if (bHitsKnown)
				{
					if (B->LastHitTime >= 0.f && Time - B->LastHitTime < 1.f)
						Attacker = B->Mind.LastAttacker;
				}
				else
				{
					Attacker = PawnOfController(Native::GetLastHitBy(B->Pawn));

					// Storm damage has no attacker, so don't guess one there.
					if ((!Attacker || Attacker == B->Pawn) && !IsInStorm(B->Pawn->GetActorLocation()))
						Attacker = GuessAttacker(B);
				}

				if (Attacker && Attacker != B->Pawn)
				{
					SetLastAttacker(B, Attacker);
					auto Where = Attacker->GetActorLocation();
					SetLastEnemy(B, Attacker);
					B->Mind.LastEnemyX = Where.X; B->Mind.LastEnemyY = Where.Y; B->Mind.LastEnemyZ = Where.Z;
					B->Mind.LastEnemySeenTime = Time;
					MaybeBuildCover(B, Where, Time);
				}
			}

			B->Mind.LastHealthAndShield = Current;
		}

		// Who most likely just shot this bot, when the game didn't say (on 26.x LastHitBy stays empty because damage
		// goes through the ability system). Bots that are firing at it count first; otherwise the enemy with line of
		// sight whose view points closest to the bot.
		inline AFortPawn* GuessAttacker(Bot* B)
		{
			if (!B->Pawn)
				return nullptr;

			auto Victim = B->Pawn->GetActorLocation();
			uint8 MyTeam = B->PlayerState ? B->PlayerState->GetTeamIndex() : 255;
			AFortPawn* Best = nullptr;
			double BestScore = 1e18;

			for (auto Other : AllBots)
			{
				if (Other != B && Other->IsAlive() && Other->Target == B->Pawn && Other->Pawn)
				{
					double Score = Dist3D(Other->Pawn->GetActorLocation(), Victim) * (Other->bFiring ? 0.1 : 1.0);

					if (Score < BestScore)
					{
						BestScore = Score;
						Best = Other->Pawn;
					}
				}
			}

			if (Best)
				return Best;

			auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
			auto& AlivePlayers = GameMode->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PC = AlivePlayers.at(i);
				auto Pawn = PC ? PC->GetMyFortPawn() : nullptr;
				auto State = PC ? Cast<AFortPlayerStateAthena>(PC->GetPlayerState()) : nullptr;

				if (!Pawn || !State || State->GetTeamIndex() == MyTeam || Pawn->GetHealth() <= 0)
					continue;

				auto From = Pawn->GetActorLocation();
				double Distance = Dist3D(From, Victim);

				if (Distance > 25000)
					continue;

				auto View = GetControlRotation(PC);
				auto ToVictim = LookAt(From, Victim);
				float Off = std::abs(NormalizeAngle((float)(ToVictim.Yaw - View.Yaw)));

				if (Off > 25.f)
					continue;

				double Score = Off * 200.0 + Distance * 0.05;

				if (Score < BestScore)
				{
					BestScore = Score;
					Best = Pawn;
				}
			}

			return Best;
		}

		// Real hits only. In the storm only a hit right before the death counts, or the storm's kills would go to an old attacker.
		inline bool WasHitLately(Bot* B, float Time)
		{
			return bHitsKnown && B->LastHitTime >= 0.f && Time - B->LastHitTime < (IsInStorm(B->LastKnownLocation) ? 1.5f : 30.f);
		}

		// Whoever gets the kill: the game's LastHitBy if set, else the attacker the brain remembered, else a guess.
		inline AFortPawn* ResolveKiller(Bot* B, float Time)
		{
			// Real hits are known: the last pawn that hit it, or nobody (storm, fall).
			bool bStorm = IsInStorm(B->LastKnownLocation);

			if (bHitsKnown)
				return WasHitLately(B, Time) ? B->Mind.LastAttacker : nullptr;

			if (B->Pawn)
			{
				if (auto Pawn = PawnOfController(Native::GetLastHitBy(B->Pawn)); Pawn && Pawn != B->Pawn)
					return Pawn;
			}

			if (B->Mind.LastAttacker && Time - B->Mind.LastDamagedTime < 8.f && B->Mind.LastAttacker->IsValidLowLevel() && B->Mind.LastAttacker != B->Pawn)
				return B->Mind.LastAttacker;

			return bStorm ? nullptr : GuessAttacker(B);
		}

		inline bool InViewCone(Bot* B, const FVector& From, const FVector& To)
		{
			if (B->Mind.Skill.FieldOfView >= 359.f)
				return true;

			float Facing = B->Mind.bAimInitialised ? B->Mind.AimYaw : (float)GetControlRotation(B->Controller).Yaw;
			float ToYaw = (float)(std::atan2(To.Y - From.Y, To.X - From.X) * 180.0 / 3.14159265358979);
			return std::abs(NormalizeAngle(ToYaw - Facing)) <= B->Mind.Skill.FieldOfView * 0.5f;
		}

		// The enemy the bot should fight, or null. Enemies are picked by threat: close, visible, hurting us, low health.
		inline AFortPawn* FindTarget(Bot* B, float Time)
		{
			auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
			auto BotLocation = B->Pawn->GetActorLocation();
			uint8 MyTeam = B->PlayerState->GetTeamIndex();
			const auto& Skill = B->Mind.Skill;

			// Walking away from a fight that went nowhere, unless somebody shoots at it.
			if (Time < B->NoFightUntil && B->NoFightUntil < Time + 60.f && Time - B->Mind.LastDamagedTime > 2.f)
				return nullptr;

			AFortPawn* Best = nullptr;
			double BestScore = -1;

			auto Consider = [&](AFortPawn* Candidate, AFortPlayerStateAthena* CandidateState) {
				if (!Candidate || !CandidateState || Candidate == B->Pawn || Candidate->IsActorBeingDestroyed())
					return;

				if (CandidateState->GetTeamIndex() == MyTeam || Candidate->GetHealth() <= 0)
					return;

				auto Where = Candidate->GetActorLocation();
				double Distance = Dist3D(Where, BotLocation);
				bool bAttacker = Candidate == B->Mind.LastAttacker && Time - B->Mind.LastDamagedTime < 3.f;
				bool bHeard = Distance < Skill.HearingRange;

				if (Distance > Skill.SightRange && !bAttacker)
					return;

				if (!bAttacker && !bHeard && !InViewCone(B, BotLocation, Where))
					return;

				if (!Native::LineOfSightTo(B->Controller, Candidate))
				{
					// Can't shoot it, but a heard or attacking enemy is worth remembering.
					if ((bAttacker || bHeard) && Time - B->Mind.LastEnemySeenTime > 0.5f)
					{
						SetLastEnemy(B, Candidate);
						B->Mind.LastEnemyX = Where.X; B->Mind.LastEnemyY = Where.Y; B->Mind.LastEnemyZ = Where.Z;
						B->Mind.LastEnemySeenTime = Time;
					}

					return;
				}

				double Score = 1.0 - Distance / (Skill.SightRange + 1.0);
				if (bAttacker) Score += 0.6;
				if (Candidate == B->Target) Score += 0.3; // Don't flick between targets.
				Score += (1.0 - Clamp01(HealthAndShield(Candidate) / 200.0)) * 0.3 * Skill.Level; // Strong bots go for weak enemies.

				if (Score > BestScore)
				{
					BestScore = Score;
					Best = Candidate;
				}
			};

			auto& AlivePlayers = GameMode->GetAlivePlayers();

			for (int i = 0; i < AlivePlayers.Num(); ++i)
			{
				auto PC = AlivePlayers.at(i);

				if (PC)
					Consider(PC->GetMyFortPawn(), Cast<AFortPlayerStateAthena>(PC->GetPlayerState()));
			}

			for (auto Other : AllBots)
			{
				if (Other != B && Other->IsAlive() && Other->State != EBotState::InBus && Other->State != EBotState::Skydiving)
					Consider(Other->Pawn, Other->PlayerState);
			}

			if (Best)
			{
				auto Where = Best->GetActorLocation();
				SetLastEnemy(B, Best);
				B->Mind.LastEnemyX = Where.X; B->Mind.LastEnemyY = Where.Y; B->Mind.LastEnemyZ = Where.Z;
				B->Mind.LastEnemySeenTime = Time;
			}

			return Best;
		}

		inline bool RemembersEnemy(Bot* B, float Time)
		{
			return B->Mind.LastEnemy && Time - B->Mind.LastEnemySeenTime < B->Mind.Skill.MemorySeconds;
		}

		inline FVector LastEnemyLocation(Bot* B)
		{
			return FVector(B->Mind.LastEnemyX, B->Mind.LastEnemyY, B->Mind.LastEnemyZ);
		}

		// ---------------------------------------------------------------- Aim

		// Turns the bot's view towards Goal at its turn rate. Returns how far off (degrees) the view still is.
		inline float TurnTowards(Bot* B, float GoalYaw, float GoalPitch, float Time)
		{
			auto& M = B->Mind;

			Nav::TakeView(B);

			if (!M.bAimInitialised)
			{
				auto Current = GetControlRotation(B->Controller);
				M.AimYaw = (float)Current.Yaw;
				M.AimPitch = (float)NormalizeAngle((float)Current.Pitch);
				M.LastAimTime = Time;
				M.TurnSpeedYaw = M.TurnSpeedPitch = 0.f;
				M.bAimInitialised = true;
			}

			float DeltaTime = (std::clamp)(Time - M.LastAimTime, 0.f, 0.1f);
			M.LastAimTime = Time;

			float MaxStep = M.Skill.TurnRate * DeltaTime;
			float DYaw = NormalizeAngle(GoalYaw - M.AimYaw);
			float DPitch = NormalizeAngle(GoalPitch - M.AimPitch);

			// Speeds up and slows down like a hand on a mouse. At a constant speed with dead stops, a spectated view jerked.
			auto Step = [&](float Off, float& Speed)
			{
				if (DeltaTime <= 0.f)
					return 0.f;

				float Wanted = (std::clamp)(Off * (1.f - std::exp(-16.f * DeltaTime)), -MaxStep, MaxStep) / DeltaTime;
				float MaxChange = M.Skill.TurnRate * 10.f * DeltaTime;
				Speed += (std::clamp)(Wanted - Speed, -MaxChange, MaxChange);
				float Move = Speed * DeltaTime;

				return Off >= 0.f ? (std::clamp)(Move, -MaxStep, Off) : (std::clamp)(Move, Off, MaxStep); // Never past the goal.
			};

			M.AimYaw = NormalizeAngle(M.AimYaw + Step(DYaw, M.TurnSpeedYaw));
			M.AimPitch = (std::clamp)(M.AimPitch + Step(DPitch, M.TurnSpeedPitch), -89.f, 89.f);

			FRotator Rotation{};
			Rotation.Yaw = M.AimYaw;
			Rotation.Pitch = M.AimPitch;
			Native::SetControlRotation(B->Controller, Rotation);

			return (std::max)(std::abs(NormalizeAngle(GoalYaw - M.AimYaw)), std::abs(NormalizeAngle(GoalPitch - M.AimPitch)));
		}

		constexpr float TierStart = 1.5f; // About 0.6 of the chance turned into hits in FISH's matches.

		// How far the head is above the middle of the pawn. Aiming 62 above it never made a headshot (0 of 211 hits).
		inline FVector HeadOffset(AFortPawn* Pawn)
		{
			static FnCall Call("/Script/Engine.SceneComponent.GetSocketLocation");
			static FName Head = UKismetStringLibrary::Conv_StringToName(L"head");
			static int MeshOffset = Pawn->GetOffset("Mesh", false);
			auto Mesh = MeshOffset == -1 ? nullptr : Pawn->Get<UObject*>(MeshOffset);
			FVector Result(0, 0, 75);

			if (!Mesh || !Call.IsValid())
				return Result;

			Call.Reset().Set("InSocketName", Head).Call(Mesh);
			auto Where = Call.Get<FVector>("ReturnValue", FVector());
			auto Middle = Pawn->GetActorLocation();
			FVector Found(Where.X - Middle.X, Where.Y - Middle.Y, Where.Z - Middle.Z);
			bool bUsable = Found.Z > 0 && Found.Z < 110 && std::abs((double)Found.X) + std::abs((double)Found.Y) < 80;
			static int Logged = 0;

			if (Logged++ < 20)
				LOG_INFO(LogBots, "FishBots: the head of {} is at {:.0f} {:.0f} {:.0f} from its middle ({}).", Pawn->GetName(), (double)Found.X, (double)Found.Y, (double)Found.Z,
					bUsable ? "aiming there" : "not usable, aiming 75 up");

			return bUsable ? Found : Result;
		}


		// The corrections are kept for the next start of the server, or every first few hundred shots are off again.
		inline std::filesystem::path GetAimFile()
		{
			std::error_code Error;
			return std::filesystem::temp_directory_path(Error) / "FishMP" / std::format("aim-{:.2f}.txt", Fortnite_Version);
		}

		inline void LoadAim()
		{
			static bool bLoaded = false;

			if (bLoaded)
				return;

			bLoaded = true;
			std::ifstream File(GetAimFile());
			float Scale = 0.f;
			int Corrections = 0;

			for (int i = 0; i < 3 && File >> Scale >> Corrections; ++i)
			{
				if (Scale < 0.3f || Scale > 1.8f || Corrections <= 0)
					continue;

				TierAim[i].Scale = Scale;
				TierAim[i].Corrections = (std::min)(Corrections, 100); // How many there were: the more, the smaller the next steps.
			}

			LOG_INFO(LogBots, "FishBots: aim corrections from earlier matches: weak {:.2f}, average {:.2f}, strong {:.2f}.", TierAim[0].Scale, TierAim[1].Scale, TierAim[2].Scale);
		}

		inline void SaveAim()
		{
			std::error_code Error;
			std::filesystem::create_directories(GetAimFile().parent_path(), Error);
			std::ofstream File(GetAimFile(), std::ios::trunc);

			for (auto& Aim : TierAim)
				File << Aim.Scale << " " << Aim.Corrections << "\n";
		}

		// Aims at the target with human-like error. Returns true when the shot would be reasonable to take.
		inline bool AimAt(Bot* B, AFortPawn* Target, EWeaponRole Role, float Time)
		{
			LoadAim();
			auto& M = B->Mind;
			const auto& Skill = M.Skill;

			auto Eye = B->Pawn->GetActorLocation();
			Eye.Z += 60;

			auto Aim = Target->GetActorLocation();
			auto Velocity = GetVelocity(Target);
			double Speed = std::sqrt(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y);
			double Distance = Dist3D(Eye, Aim);

			// How wide the body is from here, in degrees to each side.
			float Body = (float)(std::atan2(40.0, (std::max)(Distance, 100.0)) * 180.0 / 3.14159265358979);

			// A new aim point every so often, on the body or next to it. Aiming with an error in degrees made every bot a laser
			// up close, so the share of hits is set directly.
			// Not in the middle of a shotgun blast: the view swung away between the trigger and the shot.
			bool bHolding = Role == EWeaponRole::Shotgun && Time - M.TriggerSince >= 0.f && Time - M.TriggerSince < 0.3f;

			if (Time >= M.NextAimPointTime && !bHolding)
			{
				float Settling = 1.f - 0.4f * std::exp(-(Time - B->TargetSpottedTime) / (std::max)(0.05f, Skill.AimSettleTime));
				float Moving = 1.f / (1.f + 0.3f * Skill.MovingTargetPenalty * (float)Clamp01(Speed / 650.0));
				float Range = Skill.Tier == ETier::None ? Lerp(1.2f, 0.5f, (float)Clamp01((Distance - 500.0) / 6000.0))
					: DistanceFactor(Distance, Role == EWeaponRole::Sniper);
				float Chance = (std::min)(MaxHitChance, Skill.HitChance * Range * Settling * Moving * (Role == EWeaponRole::Shotgun && Skill.Tier == ETier::None ? 1.3f : 1.f));

				if (Skill.Tier != ETier::None) // TierStart makes up for the losses until there are enough shots to correct with.
					Chance = (std::min)(MaxHitChance, Chance * TierStart * TierAim[(int)Skill.Tier].Scale);


				M.bAimMisses = SkillRandom(0.f, 1.f) >= Chance;
				M.bAimAtHead = !M.bAimMisses && SkillRandom(0.f, 1.f) < (Role == EWeaponRole::Sniper && Skill.Tier == ETier::None ? Skill.HeadshotChance * 1.5f : Skill.HeadshotChance);

				if (Skill.Tier != ETier::None && !M.bAimMisses)
					(M.bAimAtHead ? TierAim[(int)Skill.Tier].HeadAims : TierAim[(int)Skill.Tier].BodyAims)++;

				M.NextAimPointTime = Time + SkillRandom(0.35f, 0.8f); // More often looks like shaking.

				if (!M.bAimMisses)
				{
					M.AimOffsetYaw = SkillRandom(-0.4f, 0.4f) * Body;
					M.AimOffsetPitch = SkillRandom(-0.3f, 0.3f) * Body;

					if (M.bAimAtHead) // It's a much smaller target.
					{
						M.AimOffsetYaw *= 0.3f;
						M.AimOffsetPitch *= 0.3f;
					}
				}
				else
				{
					// Close misses: over the target in a long burst, else to one side.
					bool bOver = B->bFiring && Time - M.TriggerSince > 0.3f && SkillRandom(0.f, 1.f) < 0.6f;
					float Side = SkillRandom(0.f, 1.f) < 0.5f ? -1.f : 1.f;
					// Degrees more, or a few pellets of a near miss hit: with 1 degree 30 of 43 blasts did some damage.
					float Pellets = Role == EWeaponRole::Shotgun ? (Skill.Tier == ETier::None ? 1.f : 4.f) : 0.f;
					M.AimOffsetYaw = bOver ? SkillRandom(-0.8f, 0.8f) * Body : Side * (SkillRandom(1.6f, 3.2f) * Body + Pellets);
					M.AimOffsetPitch = bOver ? SkillRandom(2.8f, 4.5f) * Body + Pellets : SkillRandom(-0.5f, 1.f) * Body;
				}
			}

			if (M.bAimAtHead)
			{
				auto Head = HeadOffset(Target);
				Aim.X += Head.X; Aim.Y += Head.Y; Aim.Z += Head.Z;
			}
			else
				Aim.Z += 5; // The chest; higher up, the gun's spread makes headshots nobody aimed for.

			// Lead slow projectiles.
			if (Skill.bLeadsTargets && (Role == EWeaponRole::Sniper || Role == EWeaponRole::Explosive))
			{
				double ProjectileSpeed = Role == EWeaponRole::Sniper ? 28000.0 : 6000.0;
				double Lead = Distance / ProjectileSpeed;
				Aim.X += Velocity.X * Lead;
				Aim.Y += Velocity.Y * Lead;
				Aim.Z += Velocity.Z * Lead;
			}

			auto Goal = LookAt(Eye, Aim);
			float Off = TurnTowards(B, (float)Goal.Yaw + M.AimOffsetYaw, (float)Goal.Pitch + M.AimOffsetPitch, Time);

			// Only shoot once the view is at the aim point; snipers wait for a steady aim.
			float Allowed = Role == EWeaponRole::Sniper ? 0.3f * Body : (std::max)(0.4f, 0.5f * Body);
			return Off <= Allowed;
		}

		// ---------------------------------------------------------------- Firing

		inline void Fire(Bot* B, bool bWant)
		{
			if (bWant && !B->bFiring)
			{
				static int Logged = 0;
				auto Weapon = B->Pawn->GetCurrentWeapon();
				int AmmoBefore = Weapon ? Weapon->GetAmmoCount() : -1;
				bool bLog = Logged < 60;
				int CanFire = bLog ? Native::CanFire(Weapon) : -1;
				float LastFire = bLog ? Native::LastFireTime(Weapon) : -1.f;

				bool bByController = Native::ControllerFire(B->Controller, true);

				if (!bByController)
					Native::StartFire(B->Pawn);

				B->bFiring = true;
				B->Mind.TriggerSince = Now();

				if (bLog)
				{
					Logged++;
					LOG_INFO(LogBots, "FishBots: {} fires {} at {} (ammo {} -> {}, can fire {}, last shot {:.2f} -> {:.2f}, by {}).", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot",
						Weapon ? Weapon->GetName() : "nothing", B->Target ? B->Target->GetName() : "nobody", AmmoBefore, Weapon ? Weapon->GetAmmoCount() : -1,
						CanFire, LastFire, Native::LastFireTime(Weapon), bByController ? "controller" : "pawn");
				}
			}
			else if (!bWant)
			{
				StopFiring(B);
			}
		}

		// ---------------------------------------------------------------- Aiming down sights

		// The server's "is aiming" switch on the pawn. It replicates to players, and its OnRep passes it on to the gun.
		inline void SetScoped(Bot* B, bool bScoped, float Time)
		{
			if (bScoped == B->bScoped)
				return;

			static int Offset = B->Pawn->GetOffset("bIsTargeting", false);
			static auto Mask = Offset == -1 ? (uint8_t)0 : GetFieldMask(B->Pawn->GetProperty("bIsTargeting", false));
			static UFunction* OnRep = B->Pawn->FindFunction("OnRep_IsTargeting");
			static bool bLogged = false;

			if (!bLogged)
			{
				bLogged = true;
				LOG_INFO(LogBots, "FishBots: aiming down sights is {} on this build.", Offset != -1 && OnRep ? "possible" : "NOT possible");
			}

			auto Weapon = B->Pawn->GetCurrentWeapon();
			B->bScoped = bScoped; // Also when it isn't possible, so snipers still take their time before a shot.
			B->bScopeChecked = false;
			B->ScopedSince = Time;
			B->ScopedPawnIndex = B->PawnIndex;
			B->ScopedWeaponIndex = Weapon ? Weapon->InternalIndex : -1;

			if (Offset == -1 || !OnRep)
				return;

			if (Mask == 0xFF) // A whole byte, not a bit.
				B->Pawn->Get<bool>(Offset) = bScoped;
			else
				B->Pawn->SetBitfieldValue(Offset, Mask, bScoped);

			B->Pawn->ProcessEvent(OnRep);
		}

		// Every frame on the ground: lowers the gun once nobody asks for it any more (fight over, healing, another gun,
		// Fortnite's own AI is back).
		inline void TickScope(Bot* B, float Time)
		{
			if (!B->bScoped)
				return;

			if (B->ScopedPawnIndex != B->PawnIndex)
			{
				B->bScoped = false; // That pawn is gone.
				return;
			}

			auto Weapon = B->Pawn->GetCurrentWeapon();

			if (Time > B->WantScopeUntil || Time < B->ScopedSince || (Weapon ? Weapon->InternalIndex : -1) != B->ScopedWeaponIndex)
			{
				SetScoped(B, false, Time);
				return;
			}

			// The gun can refuse to aim: its own flag tells.
			if (!B->bScopeChecked && Time - B->ScopedSince > 0.3f)
			{
				static int Logged = 0;
				B->bScopeChecked = true;

				if (Weapon && Logged++ < 40)
					LOG_INFO(LogBots, "FishBots: {} aims down the sights of {} (the gun agrees: {}).", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot",
						Weapon->GetName(), Fortnite_Version != 26.30 ? "unknown" : ((uint8*)Weapon)[0xC65] ? "yes" : "NO");
			}
		}

		// Scopes in when the weapon and the range call for it. False while the bot is still bringing the gun up.
		inline bool ScopeForShot(Bot* B, EWeaponRole Role, double Distance, float Time)
		{
			double From = Role == EWeaponRole::Sniper ? 300 : Role == EWeaponRole::Rifle ? 1200 : Role == EWeaponRole::SMG || Role == EWeaponRole::Pistol ? 1500 : 1e18;

			if (B->bScoped)
				From *= 0.75; // Not up and down all the time around the limit.

			if (Distance < From)
				return true; // From the hip; TickScope lowers the gun.

			if (Time < B->ScopeBreakUntil && B->ScopeBreakUntil < Time + 5.f)
				return false;

			B->WantScopeUntil = Time + 0.25f;
			SetScoped(B, true, Time);

			float Level = B->Mind.Skill.Level;
			return Time - B->ScopedSince >= (Role == EWeaponRole::Sniper ? Lerp(0.8f, 0.3f, Level) : Lerp(0.3f, 0.12f, Level));
		}

		// Trigger discipline by weapon: taps for shotguns, pistols and snipers, bursts for automatics.
		inline void TriggerControl(Bot* B, EWeaponRole Role, double Distance, bool bOnTarget, float Time)
		{
			const auto& Skill = B->Mind.Skill;

			if (!bOnTarget)
			{
				// Weak bots keep spraying a little while they swing round, strong ones let go.
				if (B->bFiring && SkillRandom(0.f, 1.f) < Skill.Level)
					Fire(B, false);

				return;
			}

			// Pellets do next to nothing this far away; get closer first.
			if (Role == EWeaponRole::Shotgun && Distance > 1200)
			{
				Fire(B, false);
				return;
			}

			if (Time < B->NextBurstToggle)
				return;

			switch (Role)
			{
			case EWeaponRole::Shotgun:
			case EWeaponRole::Sniper:
			case EWeaponRole::Pistol:
			case EWeaponRole::Explosive:
			{
				if (B->bFiring)
				{
					Fire(B, false);
					float Cadence = Role == EWeaponRole::Sniper ? 1.6f : Role == EWeaponRole::Shotgun ? 0.9f : Role == EWeaponRole::Explosive ? 1.4f : 0.3f;
					B->NextBurstToggle = Time + Cadence * SkillRandom(1.f, Lerp(1.8f, 1.05f, Skill.Level));

					if (Role == EWeaponRole::Sniper && SkillRandom(0.f, 1.f) < 0.5f)
						B->ScopeBreakUntil = Time + SkillRandom(0.5f, 0.9f);
				}
				else
				{
					Fire(B, true);
					B->NextBurstToggle = Time + 0.08f;
				}

				break;
			}
			default:
			{
				// Long bursts close up, short controlled bursts at range. Better bots pause less.
				double Range = Clamp01(Distance / 4000.0);

				if (B->bFiring)
				{
					Fire(B, false);
					B->NextBurstToggle = Time + SkillRandom(0.15f, Lerp(0.8f, 0.3f, Skill.Level)) * (float)(0.6 + Range);
				}
				else
				{
					Fire(B, true);
					B->NextBurstToggle = Time + SkillRandom(0.25f, 0.5f) * (float)(1.8 - Range * 1.3) * Lerp(0.8f, 1.4f, Skill.Level);
				}

				break;
			}
			}
		}

		// ---------------------------------------------------------------- Fight movement

		inline double IdealRange(EWeaponRole Role)
		{
			switch (Role)
			{
			case EWeaponRole::Shotgun: return 400;
			case EWeaponRole::SMG: return 900;
			case EWeaponRole::Pistol: return 1200;
			case EWeaponRole::Rifle: return 2200;
			case EWeaponRole::Sniper: return 5000;
			case EWeaponRole::Explosive: return 2000;
			case EWeaponRole::Melee: return 100;
			default: return 1500;
			}
		}

		inline void MoveInFight(Bot* B, const FVector& TargetLocation, double Distance, EWeaponRole Role, float Time)
		{
			auto& M = B->Mind;
			const auto& Skill = M.Skill;
			auto Location = B->Pawn->GetActorLocation();
			double Ideal = IdealRange(Role);

			// Strafe point: sideways to the target, changing every so often.
			if (Time >= M.NextStrafeTime)
			{
				double DX = TargetLocation.X - Location.X, DY = TargetLocation.Y - Location.Y;
				double Len = (std::max)(1.0, std::sqrt(DX * DX + DY * DY));

				// Mostly on in the same direction: a new side every time was a shuffle over the same few metres.
				if (SkillRandom(0.f, 1.f) < 0.35f)
					M.StrafeSide = -M.StrafeSide;

				double Side = M.StrafeSide;
				// Weaker players mostly stand or walk straight while they shoot.
				double Strafe = SkillRandom(0.f, 1.f) < Lerp(0.3f, 0.95f, Skill.Level) ? Skill.StrafeDistance * SkillRandom(0.5f, 1.f) : 0.0;

				if (B->bScoped)
					Strafe *= 0.4;

				// Sideways, plus closer to reach the ideal range. Too close, players sidestep; they only sometimes back off, and only
				// from someone right in front of them. Bots with a rifle or sniper used to walk backwards from anyone within 13 to 30 m.
				double Approach = Distance > Ideal * 1.3 ? 1.0 : 0.0;

				if (Distance < 300 && Ideal > 300 && SkillRandom(0.f, 1.f) < 0.25f)
				{
					Approach = -0.4;
					Strafe = (std::max)(Strafe, Skill.StrafeDistance * 0.8); // At an angle.
				}
				else if (Distance < Ideal * 0.6 && Strafe == 0.0 && SkillRandom(0.f, 1.f) < 0.5f)
					Strafe = Skill.StrafeDistance * SkillRandom(0.5f, 1.f);

				M.StrafeX = Location.X + (-DY / Len) * Strafe * Side + (DX / Len) * Approach * 600.0;
				M.StrafeY = Location.Y + (DX / Len) * Strafe * Side + (DY / Len) * Approach * 600.0;
				M.NextStrafeTime = Time + SkillRandom(Lerp(1.6f, 0.45f, Skill.Level), Lerp(2.6f, 1.1f, Skill.Level));

				if (!B->bScoped && SkillRandom(0.f, 1.f) < Skill.JumpChance * 3.f)
					Native::Jump(B->Pawn);
			}

			FVector Goal(M.StrafeX, M.StrafeY, Location.Z);

			// Far away: just close the gap.
			if (Distance > Ideal * 2.0 && Distance > 2500)
				Goal = TargetLocation;

			// There: stay until the next step is picked. Walking on towards a passed point is a step backwards, over and over.
			if (Dist2D(Location, Goal) < 60)
			{
				M.StrafeX = Location.X;
				M.StrafeY = Location.Y;
				return;
			}

			MoveTowards(B, Goal, false);
		}

		// ---------------------------------------------------------------- Combat

		// Replaces the old ThinkCombat. Runs every frame while the bot is fighting.
		inline void ThinkCombat(Bot* B, float Time)
		{
			auto& M = B->Mind;

			if (!B->bHasWeapon)
			{
				StopFiring(B);
				SetTarget(B, nullptr);
				M.bAimInitialised = false;
				B->State = EBotState::Looting;
				B->LootingGiveUpTime = Time + M.Skill.LootTime;
				return;
			}

			auto Target = B->Target;
			bool bVisible = Target && !Target->IsActorBeingDestroyed() && Target->GetHealth() > 0 && Native::LineOfSightTo(B->Controller, Target);

			if (!bVisible)
			{
				Fire(B, false);
				SetTarget(B, nullptr);

				// Push the last known position, or give up and go back to roaming.
				if (RemembersEnemy(B, Time) && M.Skill.Aggression >= 0.5f && !IsHealing(B))
				{
					auto Last = LastEnemyLocation(B);

					if (Dist2D(B->Pawn->GetActorLocation(), Last) > 250)
					{
						MoveTowards(B, Last, true); // Turns the view too.

						// Keep looking: someone might pop out.
						if (Time >= B->NextThinkTime)
						{
							B->NextThinkTime = Time + 0.25f;

							if (auto NewTarget = FindTarget(B, Time))
							{
								SetTarget(B, NewTarget);
								B->TargetSpottedTime = Time;
							}
						}

						return;
					}
				}

				if (!B->bViewOurs) // Else the view goes on from where it is.
					M.bAimInitialised = false;

				M.PiecesThisFight = 0;
				B->State = EBotState::Roaming;
				return;
			}

			auto BotLocation = B->Pawn->GetActorLocation();
			auto TargetLocation = Target->GetActorLocation();
			double Distance = Dist3D(BotLocation, TargetLocation);

			SetLastEnemy(B, Target);
			M.LastEnemyX = TargetLocation.X; M.LastEnemyY = TargetLocation.Y; M.LastEnemyZ = TargetLocation.Z;
			M.LastEnemySeenTime = Time;

			// Decisions a few times a second: weapon, building, switching to a bigger threat.
			if (Time >= B->NextThinkTime)
			{
				B->NextThinkTime = Time + 0.25f;
				UpdateDamage(B, Time);
				EquipForRange(B, Distance, Time);
				MaybeRampRush(B, TargetLocation, Distance, Time);

				if (auto Better = FindTarget(B, Time); Better && Better != Target)
				{
					SetTarget(B, Better);
					Target = Better;
					B->TargetSpottedTime = Time;
					TargetLocation = Target->GetActorLocation();
					Distance = Dist3D(BotLocation, TargetLocation);
				}
			}

			auto Role = CurrentRole(B);
			bool bOnTarget = AimAt(B, Target, Role, Time);
			MoveInFight(B, TargetLocation, Distance, Role, Time);

			if (!B->bHasWeapon || Time - B->TargetSpottedTime < M.Skill.ReactionTime)
				return;

			// Bots have infinite ammo in their magazine, like the infinite ammo server option.
			if (auto Weapon = B->Pawn->GetCurrentWeapon())
			{
				int Ammo = Weapon->GetAmmoCount();
				M.FightDistance = Distance;

				// For the accuracy line in the log.
				if (M.CountedWeapon == Weapon && Ammo < M.CountedAmmo)
				{
					// Never more than a few between two frames; a bigger drop is the game correcting the magazine.
					B->LastShotTime = Time;
					int Used = (std::min)(M.CountedAmmo - Ammo, Role == EWeaponRole::Shotgun || Role == EWeaponRole::Sniper ? 1 : 3);

					if (Role != EWeaponRole::Explosive) // Their hits come in without a victim, so they aren't counted.
					{
						// Far shots should hit less, so the correction doesn't make up for them.
						int Before = TierAim[0].Corrections + TierAim[1].Corrections + TierAim[2].Corrections;
						CountTierShots(M.Skill.Tier, M.Skill.HitChance * DistanceFactor(Distance, Role == EWeaponRole::Sniper), Used);

						if (TierAim[0].Corrections + TierAim[1].Corrections + TierAim[2].Corrections != Before)
							SaveAim();

						DistanceShots[DistanceStep(Distance)] += Used;
					}


					if (Role == EWeaponRole::Shotgun)
					{
						BlastsCounted += Used;

						// Only 1 to 2% of blasts hit in a real match; this shows where they went.
						static int Logged = 0;

						if (Logged++ < 80)
							LOG_INFO(LogBots, "FishBots shotgun shot: {} used {} ammo at {:.0f}, meant to {}, view off by {:.1f} {:.1f} degrees, on target {}.", Weapon->GetName(),
								M.CountedAmmo - Ammo, Distance, M.bAimMisses ? "miss" : "hit", M.AimOffsetYaw, M.AimOffsetPitch, bOnTarget);
						PelletsCounted += Used * PelletsPerShot((UFortWeaponItemDefinition*)Weapon->GetWeaponData());
					}
					else
					{
						ShotsCounted[(int)Role] += Used;
					}

					Shots28::OnBotShot(B, Weapon, Used); // 28.00: nobody else works out what its bullets hit.
				}

				// To the gun's own size: the game took anything above it away again, which looked like shots (a sniper shot counted
				// as 29).
				int Magazine = ((UFortWeaponItemDefinition*)Weapon->GetWeaponData())->GetClipSize();

				if (Magazine <= 0)
					Magazine = 30;

				if (Ammo < (std::min)(5, Magazine))
				{
					Native::SetAmmo(Weapon, Magazine);
					Ammo = Weapon->GetAmmoCount();
				}

				M.CountedWeapon = Weapon;
				M.CountedAmmo = Ammo;
			}

			// Weapon raised first; snipers never shoot from the hip at range.
			bool bReady = ScopeForShot(B, Role, Distance, Time);

			if (!bReady)
			{
				Fire(B, false);
				return;
			}

			TriggerControl(B, Role, Distance, bOnTarget, Time);
		}

		// ---------------------------------------------------------------- Out of combat

		// Runs at the start of each ground decision. Returns true when the brain handled this decision (the bot is
		// healing, or chasing a remembered enemy) and the old looting/roaming logic should be skipped.
		inline bool ThinkGround(Bot* B, float Time)
		{
			UpdateDamage(B, Time);
			TickMaterials(B, Time);

			if (TickHeal(B, Time))
				return true;

			// Unarmed bots keep looting instead of running at enemies with a pickaxe.
			if (auto Target = B->bHasWeapon ? FindTarget(B, Time) : nullptr)
			{
				CancelHeal(B);

				if (Target != B->Target)
					B->TargetSpottedTime = Time;

				SetTarget(B, Target);
				B->State = EBotState::Fighting;
				EquipForRange(B, Dist3D(B->Pawn->GetActorLocation(), Target->GetActorLocation()), Time);
				return true;
			}

			if (TryStartHeal(B, Time))
				return true;

			// Shot from somewhere we can't see, or heard someone: turn and look that way, strong bots go and check.
			if (RemembersEnemy(B, Time))
			{
				auto Last = LastEnemyLocation(B);
				auto Eye = B->Pawn->GetActorLocation();
				auto Look = LookAt(Eye, Last);

				if (!HasServerFixes() || (!B->bHasMoveTarget && !B->TargetContainer))
				{
					TurnTowards(B, (float)Look.Yaw, 0.f, Time);
				}
				else if (Time - B->Mind.LastDamagedTime < 1.5f) // Walking: look where the shots come from, not all the time.
				{
					B->LookAtYaw = (float)Look.Yaw;
					B->LookAtUntil = Time + 1.f;
				}

				if (Dist2D(Eye, Last) < 350)
				{
					B->Mind.LastEnemy = nullptr; // Been there, nobody. Else it's sent back until it forgets them.
				}
				else if (B->Mind.Skill.Aggression >= 0.6f)
				{
					B->MoveTarget = Last;
					B->bHasMoveTarget = true;
					B->State = EBotState::Roaming;
				}

				return false;
			}

			// While our brain has the view, starting over 4 times a second only made it jerk and turn late.
			if (!B->bViewOurs)
				B->Mind.bAimInitialised = false;

			return false;
		}

		// ---------------------------------------------------------------- Storm

		// Replaces PickRoamTarget: better bots head into the next circle earlier and deeper.
		inline void PickRoamTarget(Bot* B)
		{
			FVector Center;
			float Radius = 0;
			auto Location = B->Pawn->GetActorLocation();
			const auto& Skill = B->Mind.Skill;

			if (GetSafeZone(Center, Radius) && Dist2D(Location, Center) > Radius * Skill.StormLead)
			{
				float Depth = Lerp(0.5f, 0.25f, Skill.Level); // Strong bots aim nearer the middle.
				B->MoveTarget = Center;
				B->MoveTarget.X += RandomRange(-Radius * Depth, Radius * Depth);
				B->MoveTarget.Y += RandomRange(-Radius * Depth, Radius * Depth);
			}
			else
			{
				float Wander = Lerp(4500.f, 2500.f, Skill.Level); // Strong bots don't wander off across the map.

				// Roughly onwards. Any direction meant turning back every other time, so bots paced between two spots.
				if (B->Heading < -900.f)
					B->Heading = RandomRange(-180.f, 180.f);

				double Angle = (B->Heading + RandomRange(-50.f, 50.f)) * 3.14159265358979 / 180.0, Distance = Wander * RandomRange(0.8f, 1.6f);
				B->MoveTarget = FVector(Location.X + std::cos(Angle) * Distance, Location.Y + std::sin(Angle) * Distance, Location.Z);

				// Stay inside the circle when there is one.
				if (Radius > 0 && Dist2D(B->MoveTarget, Center) > Radius * 0.8f)
				{
					B->MoveTarget.X = (B->MoveTarget.X + Center.X) * 0.5;
					B->MoveTarget.Y = (B->MoveTarget.Y + Center.Y) * 0.5;
				}
			}

			B->Heading = (float)LookAt(FVector(Location.X, Location.Y, 0), FVector(B->MoveTarget.X, B->MoveTarget.Y, 0)).Yaw;
			B->bHasMoveTarget = true;
		}

		// ---------------------------------------------------------------- Drop

		// Picks a chest to drop at. Strong bots compare a few and take the one fewer other bots are heading for.
		inline FVector PickDropSpot(Bot* B, const std::vector<FVector>& Spots, const FVector& Fallback)
		{
			if (Spots.empty())
				return Fallback;

			if (!B->Mind.Skill.bAvoidsHotDrops)
				return Spots.at(std::rand() % Spots.size());

			FVector Best = Spots.at(std::rand() % Spots.size());
			int BestCrowd = INT_MAX;

			for (int Try = 0; Try < 6; ++Try)
			{
				const auto& Candidate = Spots.at(std::rand() % Spots.size());
				int Crowd = 0;

				for (auto Other : AllBots)
				{
					if (Other != B && Other->JumpTime != 0.f && Dist2D(Other->DropLocation, Candidate) < 5000)
						++Crowd;
				}

				if (Crowd < BestCrowd)
				{
					BestCrowd = Crowd;
					Best = Candidate;
				}
			}

			return Best;
		}
	}
}
