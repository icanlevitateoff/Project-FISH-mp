#pragma once

// 11.50 to 13.40: supply drops. On 12.00 and 12.61 the only ones in the tests were those that stand in the vaults (AthenaSupplyDrop_Vault);
// none came down from the sky. So if the game sent none by the second circle, one comes in every storm phase, inside the circle.
// How many there were in the real game isn't documented; one per phase is a guess. "Drops12:" in the log, -nosupplydrops turns them off.

#include "reboot.h"
#include "drops26.h"
#include "fishbots_stuck.h"
#include "FortGameModeAthena.h"
#include "nav11.h"
#include <cmath>

namespace Drops12
{
	constexpr double Height = 9000; // cm above the ground

	inline bool IsFromTheSky(AActor* Drop)
	{
		auto Name = ((UObject*)Drop->ClassPrivate)->GetName();
		return Name.find("Vault") == std::string::npos && Name.find("Llama") == std::string::npos;
	}

	inline void TickUnguarded()
	{
		static UObject* World = nullptr;
		static int Phase = -1, Left = 0, Tries = 0;
		static bool bGames = false; // The game sends its own.
		static bool bOurs = false; // There is one of ours already.
		static float Next = 0.f;
		auto GameMode = Cast<AFortGameModeAthena>(GetWorld()->GetGameMode());
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
		float Time = FishBots::Now();

		if (World != GetWorld())
		{
			World = GetWorld();
			Phase = -1;
			Left = Tries = 0;
			bGames = bOurs = false;
			Next = 0.f;
		}

		if (Time < Next || bGames || !GameMode || !GameState || GameState->GetGamePhase() != EAthenaGamePhase::SafeZones)
			return;

		Next = Time + 5.f;
		static int PhaseOffset = GameMode->GetOffset("SafeZonePhase", false);
		int Now = PhaseOffset != -1 ? GameMode->Get<int>(PhaseOffset) : -1;

		if (Now != Phase)
		{
			Phase = Now;
			Left = Phase >= 1 && Phase <= 6; // The last circles are too small.
			Tries = 0;
			Next = Time + 15.f;
			return;
		}

		if (!bOurs)
		{
			for (auto Drop : Nav11::FindActors(L"/Script/FortniteGame.FortAthenaSupplyDrop"))
			{
				if (Drop && Drop->ClassPrivate && IsFromTheSky(Drop))
				{
					bGames = true;
					LOG_INFO(LogDev, "Drops12: the game sends its own ({}).", Drop->GetName());
					return;
				}
			}
		}

		FVector Center;
		float Radius = 0.f;

		if (Left <= 0 || Tries >= 10 || !FishBots::GetSafeZone(Center, Radius) || Radius < 1000.f)
			return;

		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		auto Class = Drops26::GetMapsDropClass();

		if (!Class)
			Class = LoadObject<UClass>(std::string(Drops26::DropPath), BlueprintClass);

		AActor* Anyone = nullptr;

		for (auto Pawn : Nav11::FindActors(L"/Script/FortniteGame.FortPlayerPawnAthena"))
		{
			if (Pawn && !Pawn->IsActorBeingDestroyed())
				Anyone = Pawn;
		}

		if (!Class || !Anyone)
			return;

		++Tries;
		float Angle = FishBots::RandomRange(0.f, 6.283f), Far = Radius * 0.9f * std::sqrt(FishBots::RandomRange(0.f, 1.f));
		FVector From(Center.X + std::cos(Angle) * Far, Center.Y + std::sin(Angle) * Far, 20000), To(From.X, From.Y, -10000);
		auto Hit = FishBots::Stuck::Trace(Anyone, From, To);

		if (!Hit.bHit || !Hit.bFloor)
			return;

		auto Place = Hit.Where;
		Place.Z += Height;
		auto Drop = Drops26::Spawn(Class, Place);
		--Left;
		bOurs |= Drop != nullptr;
		LOG_INFO(LogDev, "Drops12: {} over {:.0f} {:.0f} {:.0f} in storm phase {} ({}).", Drop ? Drop->GetName() : "refused by the game", (double)Hit.Where.X, (double)Hit.Where.Y, (double)Hit.Where.Z, Phase, ((UObject*)Class)->GetName());
	}

	inline void Tick()
	{
		static bool bOff = !UsesGameBots() || AI26::HasFlag("-nosupplydrops");
		void* Address = nullptr;

		if (bOff || !Globals::bStartedListening)
			return;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bOff = true;
			LOG_ERROR(LogDev, "Drops12: caught a crash at exe+0x{:x}; off until the server restarts.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
