#pragma once

// FishBots skill profiles.
//
// Every bot gets one skill value from 0 (brand new player) to 1 (very strong player) when it spawns. All of its
// behaviour numbers (reaction time, aim error, how fast it turns, whether it builds, when it heals, when it rotates
// to the storm) are worked out from that one value, so a lobby has a spread of weak and strong bots, like the
// official matchmaking bots, instead of 99 copies of the same bot.
//
// The intelligence setting picks where that skill value comes from:
//   Official: 10% weak and 90% average bots (Tiers below). Strong ones are only for Smart (FISH).
//   Smart:    every bot is a strong player (fast reactions, builds when shot, heals, rotates early), with the strong tier's aim.
//   Custom:   the old Accuracy and Reaction time sliders, for people who want to tune by hand.
//
// This file has no engine dependencies on purpose, so the numbers can be read and tuned in one place.

#include <algorithm>
#include <random>
#include <cstdint>
#include <cmath>
#include <vector>

class AFortPawn;
class UFortItem;

namespace FishBots
{
	enum class EBotIntelligence : uint8_t
	{
		Official = 0,
		Smart = 1,
		Custom = 2,
	};

	inline EBotIntelligence Intelligence = EBotIntelligence::Official;

	// Share of bots that use Smart skill even when the setting is Official (0 = none). Lets a host sprinkle a few
	// sweaty bots into a normal lobby.
	inline float SmartBotShare = 0.f;

	inline const char* IntelligenceName(EBotIntelligence Value)
	{
		switch (Value)
		{
		case EBotIntelligence::Official: return "Official";
		case EBotIntelligence::Smart: return "Smart";
		case EBotIntelligence::Custom: return "Custom";
		}

		return "?";
	}

	constexpr float MaxHitChance = 0.55f; // No bot is more accurate than this, at any distance.

	enum class ETier : uint8_t { Weak, Average, Strong, None };

	// What the bots of a tier should really achieve in a match, and the rarest loot they take (0 common .. 5 mythic).
	struct FTier
	{
		const char* Name;
		float MinHits, MaxHits;   // Share of shots that hit.
		float Headshots;          // Share of the hits aimed at the head.
		int MaxRarity;
		float MinLevel, MaxLevel; // Everything else: reactions, movement, building, healing.
	};

	inline const FTier Tiers[] = {
		{ "weak", 0.06f, 0.08f, 0.005f, 2, 0.05f, 0.15f },
		{ "average", 0.09f, 0.12f, 0.075f, 3, 0.2f, 0.45f },
		{ "strong", 0.13f, 0.16f, 0.1f, 5, 0.6f, 0.8f },
	};

	// Range, moving targets and the gun's own spread change how many shots hit, so each tier's aim is corrected with what
	// its bots really hit.
	struct FTierAim
	{
		int Shots = 0, Hits = 0;           // Since the last correction.
		int MatchShots = 0, MatchHits = 0, HeadAims = 0, BodyAims = 0, Heads = 0; // For the log.
		double Wanted = 0.0;               // Hits its bots should have had with those shots.
		double MatchWanted = 0.0;          // The same for the whole match (botscore.h).
		float Scale = 1.f;
		int Corrections = 0;
	};

	inline FTierAim TierAim[3];

	// How much harder a shot is at this distance: 1.5 up close, 1 at 20 m, 0.45 at 50 m, 0.2 at 80 m (FISH). Scopes help.
	inline float DistanceFactor(double Distance, bool bSniper)
	{
		if (bSniper)
			Distance /= 2.5;

		return (float)(std::max)(0.1, 1.5 * std::exp(-(std::max)(0.0, Distance - 500.0) / 3700.0));
	}

	// Shots and hits by distance, for the log.
	constexpr int DistanceSteps = 4;
	inline int DistanceShots[DistanceSteps] = {}, DistanceHits[DistanceSteps] = {};
	inline int DistanceStep(double Distance) { return Distance < 1500 ? 0 : Distance < 3500 ? 1 : Distance < 6000 ? 2 : 3; }

	inline void CountTierShots(ETier Tier, float Target, int Shots)
	{
		if (Tier == ETier::None)
			return;

		auto& Aim = TierAim[(int)Tier];
		Aim.Shots += Shots;
		Aim.MatchShots += Shots;
		Aim.Wanted += (double)Target * Shots;
		Aim.MatchWanted += (double)Target * Shots;

		if (Aim.Shots < 150)
			return;

		// Smaller steps each time: 150 shots are few enough for luck to matter, and several in a row hit or miss together. The step has
		// to grow evenly with the hits. With the root of wanted / hits, unlucky rounds raised it more than lucky ones lowered it, so
		// bots hit about 10% too much for good.
		double Step = (std::max)(0.08, 0.8 / (1.0 + 0.5 * Aim.Corrections++));
		double Factor = 1.0 + Step * (1.0 - Aim.Hits / (std::max)(1.0, Aim.Wanted));
		Aim.Scale = (std::clamp)(Aim.Scale * (float)(std::clamp)(Factor, 0.5, 1.5), 0.3f, 1.8f);
		Aim.Shots = Aim.Hits = 0;
		Aim.Wanted = 0.0;
	}

	inline void CountTierHead(ETier Tier)
	{
		if (Tier != ETier::None)
			TierAim[(int)Tier].Heads++;
	}

	inline void CountTierHit(ETier Tier)
	{
		if (Tier == ETier::None)
			return;

		TierAim[(int)Tier].Hits++;
		TierAim[(int)Tier].MatchHits++;
	}

	struct BotSkill
	{
		float Level = 0.3f; // 0..1, everything below is derived from it.
		ETier Tier = ETier::None;
		int MaxRarity = 5;             // Leaves rarer loot on the ground.

		// Seeing.
		float SightRange = 6000.f;     // Unreal units.
		float FieldOfView = 120.f;     // Degrees, full cone. Bots don't see behind them.
		float HearingRange = 1500.f;   // Enemies this close are noticed even outside the cone (footsteps, shots).
		float MemorySeconds = 4.f;     // How long a bot remembers where an enemy it lost sight of was.

		// Shooting.
		float ReactionTime = 0.45f;    // Seconds between spotting someone and the first shot.
		float HitChance = 0.29f;       // Share of shots that go at the body from 20 m at a standing target, once settled.
		float AimSettleTime = 1.f;     // Seconds until the first, less accurate shots at a new target are over.
		float TurnRate = 360.f;        // Degrees per second the bot can turn its view.
		float MovingTargetPenalty = 1.f; // How much harder a sprinting target is to hit.
		float HeadshotChance = 0.05f;  // Chance a shot is aimed at the head instead of the chest.
		bool bLeadsTargets = false;    // Aims ahead of moving targets with slow projectiles (snipers, rockets).
		bool bPicksWeaponForRange = false; // Shotgun up close, AR mid range, sniper far.

		// Moving in a fight.
		float StrafeDistance = 250.f;
		float JumpChance = 0.02f;      // Per decision while fighting.
		float Aggression = 0.5f;       // 0 holds position, 1 always pushes the last place it saw an enemy.

		// Survival.
		float BuildChance = 0.05f;     // Chance to throw up cover when it takes damage.
		bool bRampRushes = false;      // Builds ramps to take height when pushing.
		float HealBelow = 45.f;        // Heals or shields when health + shield (out of 200) is below this share x 2.
		float HealSafeTime = 4.f;      // Seconds without being shot before it dares to heal.
		float StormLead = 0.9f;        // Starts moving into the next circle when outside this share of its radius.

		// Looting and landing.
		float LootRadius = 4000.f;
		float LootTime = 50.f;
		bool bAvoidsHotDrops = false;  // Lands where fewer other bots are heading.
	};

	inline float Lerp(float A, float B, float T) { return A + (B - A) * T; }

	inline float SkillRandom(float Min, float Max)
	{
		static std::mt19937 Rng{ std::random_device{}() };
		std::uniform_real_distribution<float> Dist(Min, Max);
		return Dist(Rng);
	}

	// Builds a full profile from one skill value.
	inline BotSkill MakeSkill(float Level)
	{
		float S = (std::clamp)(Level, 0.f, 1.f);
		BotSkill K;
		K.Level = S;

		K.SightRange = Lerp(4500.f, 9500.f, S);
		K.FieldOfView = Lerp(110.f, 210.f, S);
		K.HearingRange = Lerp(700.f, 2800.f, S);
		K.MemorySeconds = Lerp(2.5f, 12.f, S);

		K.ReactionTime = Lerp(1.1f, 0.18f, S);
		// For Custom and henchmen; the tiers have their own. The gun's own spread and moving targets take about a third.
		K.HitChance = Lerp(0.3f, 0.75f, S);
		K.AimSettleTime = Lerp(1.8f, 0.3f, S);
		K.TurnRate = Lerp(200.f, 1000.f, S);
		K.MovingTargetPenalty = Lerp(1.8f, 0.3f, S);
		K.HeadshotChance = Lerp(0.02f, 0.4f, S);
		K.bLeadsTargets = S >= 0.6f;
		K.bPicksWeaponForRange = S >= 0.25f;

		K.StrafeDistance = Lerp(120.f, 650.f, S);
		K.JumpChance = Lerp(0.01f, 0.12f, S);
		K.Aggression = Lerp(0.3f, 0.85f, S);

		K.BuildChance = S < 0.2f ? 0.f : Lerp(0.f, 0.9f, (S - 0.2f) / 0.8f);
		K.bRampRushes = S >= 0.7f;
		K.HealBelow = Lerp(0.3f, 0.7f, S);
		K.HealSafeTime = Lerp(5.f, 1.5f, S);
		K.StormLead = Lerp(0.95f, 0.55f, S);

		K.LootRadius = Lerp(3000.f, 6000.f, S);
		K.LootTime = Lerp(40.f, 90.f, S);
		K.bAvoidsHotDrops = S >= 0.5f;
		return K;
	}

	// Triangular distribution: most values near Mode, none outside Min..Max.
	inline float Triangular(float Min, float Mode, float Max)
	{
		float U = SkillRandom(0.f, 1.f);
		float F = (Mode - Min) / (Max - Min);

		if (U < F)
			return Min + std::sqrt(U * (Max - Min) * (Mode - Min));

		return Max - std::sqrt((1.f - U) * (Max - Min) * (Max - Mode));
	}

	inline BotSkill MakeTierSkill(ETier Tier, float Level)
	{
		const auto& T = Tiers[(int)Tier];
		auto K = MakeSkill(Level);
		K.Tier = Tier;
		K.HitChance = SkillRandom(T.MinHits, T.MaxHits);
		K.HeadshotChance = T.Headshots;
		K.MaxRarity = T.MaxRarity;
		return K;
	}

	// Picks a skill profile for a new bot from the intelligence setting. Accuracy and ReactionTime are the old
	// sliders, only used by Custom.
	inline BotSkill RollSkill(float Accuracy, float ReactionTime)
	{
		bool bSmart = Intelligence == EBotIntelligence::Smart || (Intelligence == EBotIntelligence::Official && SkillRandom(0.f, 1.f) < SmartBotShare);

		if (Intelligence == EBotIntelligence::Custom)
		{
			auto K = MakeSkill(Accuracy);
			K.ReactionTime = ReactionTime;
			return K;
		}

		if (bSmart)
			return MakeTierSkill(ETier::Strong, Triangular(0.7f, 0.85f, 1.f));

		// One weak bot in every ten, in random order, so small lobbies get the same mix.
		static std::vector<ETier> Bag;

		if (Bag.empty())
		{
			Bag.assign(10, ETier::Average);
			Bag[0] = ETier::Weak;
		}

		int Pick = (std::min)((int)SkillRandom(0.f, (float)Bag.size()), (int)Bag.size() - 1);
		auto Tier = Bag[Pick];
		Bag.erase(Bag.begin() + Pick);
		return MakeTierSkill(Tier, SkillRandom(Tiers[(int)Tier].MinLevel, Tiers[(int)Tier].MaxLevel));
	}

	// What a bot remembers between decisions.
	struct BotMind
	{
		BotSkill Skill;

		// Aim.
		float TurnSpeedYaw = 0.f, TurnSpeedPitch = 0.f; // Degrees per second.
		float AimYaw = 0.f, AimPitch = 0.f; // Where the bot's view points right now (turns towards the goal at TurnRate).
		float LastAimTime = 0.f;
		bool bAimInitialised = false;
		bool bAimAtHead = false;
		float NextAimPointTime = 0.f;
		float AimOffsetYaw = 0.f, AimOffsetPitch = 0.f;
		double FightDistance = 0.0; // To its target, at the last shot check.
		bool bAimMisses = false;    // This aim point is next to the target on purpose.
		float TriggerSince = 0.f;   // When the current burst started; long bursts miss upwards, like recoil.

		// Enemies.
		AFortPawn* LastEnemy = nullptr;
		int LastEnemyIndex = -1;  // Object array slots of the pointers here, checked every tick (fishbots.h).
		int LastAttackerIndex = -1;
		int HealingItemIndex = -1;
		double LastEnemyX = 0, LastEnemyY = 0, LastEnemyZ = 0;
		float LastEnemySeenTime = -1000.f;
		float LastDamagedTime = -1000.f;
		float LastHealthAndShield = 200.f;
		AFortPawn* LastAttacker = nullptr;

		// Weapons.
		void* CountedWeapon = nullptr; // Only compared, never used.
		int CountedAmmo = 0;
		float NextWeaponSwapTime = 0.f;

		// Healing.
		UFortItem* HealingItem = nullptr;
		float HealEndTime = 0.f;

		// Building.
		float NextBuildTime = 0.f;
		int PiecesThisFight = 0;

		// Fight movement.
		float NextStrafeTime = 0.f;
		double StrafeSide = 1.0;
		double StrafeX = 0, StrafeY = 0;
	};
}
