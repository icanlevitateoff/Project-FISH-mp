#pragma once

// FISH's idea: bots sometimes go out of their way to a bounce plant or launch pad and let it throw them. Walking into one is
// enough, the game does the rest. (Fortnite's own AI already takes ziplines and ascenders.)

#include "fishbots.h"
#include "fishbots_stuck.h"

namespace FishBots::Mobility
{
	enum EKind { Plant, Pad, KindCount };

	struct FDevice { FVector Where; EKind Kind; };

	inline std::vector<FDevice> Devices;
	inline int Worked[KindCount] = {}, Failed[KindCount] = {};

	inline const char* KindName(int Kind) { return Kind == Plant ? "bounce plant" : "launch pad"; }

	// The ones on loaded parts of the map, looked up once for all bots.
	inline void Refresh(float Time)
	{
		static float Next = -1.f;

		if (Time < Next && Next < Time + 30.f)
			return;

		Next = Time + 15.f;
		Devices.clear();

		auto Look = [](const char* ClassPath, const char* Part, EKind Kind)
		{
			auto Class = FindObject<UClass>(ClassPath);

			if (!Class)
				return;

			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Class);

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);

				if (Actor && !Actor->IsActorBeingDestroyed() && ((UObject*)Actor->ClassPrivate)->GetName().find(Part) != std::string::npos)
					Devices.push_back({ Actor->GetActorLocation(), Kind });
			}

			Actors.Free();
		};

		Look("/Script/FortniteGame.BuildingGameplayActor", "BouncePadPlant", Plant);
		Look("/Script/FortniteGame.BuildingTrap", "Launch_Pad", Pad);

		static size_t Most = 0;

		if (Devices.size() > Most)
		{
			Most = Devices.size();
			LOG_INFO(LogBots, "FishBots: {} bounce plants and launch pads on the loaded map.", Devices.size());
		}
	}

	// Called at every decision of a bot on the ground, whoever drives it: sometimes picks one that's roughly on its way.
	inline void Watch(Bot* B, float Time)
	{
		if (Fortnite_Version < 26 || B->bBouncing)
			return;

		if (B->NextBounceTime < 0.f || B->NextBounceTime > Time + 120.f)
			B->NextBounceTime = Time + RandomRange(10.f, 40.f); // Not all at once.

		if (Time < B->NextBounceTime)
			return;

		B->NextBounceTime = Time + RandomRange(15.f, 40.f);

		if (!B->bHasWeapon || B->State == EBotState::Fighting || B->SmashActor || B->LedgeUntil >= 0.f || Brain::IsHealing(B)
			|| Native::GetMovementMode(B->Pawn) != 1 || RandomRange(0.f, 1.f) > 0.5f)
			return;

		Refresh(Time);

		// Where it wants to go: its goal, the next circle, or the way it's walking.
		auto Location = B->Pawn->GetActorLocation();
		FVector Goal = B->MoveTarget, Center;
		float Radius = 0.f;
		bool bGoal = (!B->bNative || B->bTreePaused) && B->bHasMoveTarget;

		if (!bGoal && GetSafeZone(Center, Radius) && Dist2D(Location, Center) > Radius)
		{
			Goal = Center;
			bGoal = true;
		}

		if (!bGoal)
		{
			auto Velocity = Native::GetVelocityPtr(B->Pawn);
			double Speed = Velocity ? std::sqrt((double)(Velocity->X * Velocity->X + Velocity->Y * Velocity->Y)) : 0.0;

			if (Speed < 100)
				return;

			Goal = FVector(Location.X + Velocity->X / Speed * 5000, Location.Y + Velocity->Y / Speed * 5000, Location.Z);
		}

		double Straight = Dist2D(Location, Goal), Best = Straight * 1.3 + 300;
		const FDevice* Chosen = nullptr;

		if (Straight < 3000) // Not worth it.
			return;

		for (auto& Device : Devices)
		{
			double There = Dist2D(Location, Device.Where);

			if (There < 200 || There > 2500 || std::abs((double)(Device.Where.Z - Location.Z)) > 500 || (Failed[Device.Kind] >= 5 && Worked[Device.Kind] == 0))
				continue;

			double Way = There + Dist2D(Device.Where, Goal);

			if (Way < Best)
			{
				Best = Way;
				Chosen = &Device;
			}
		}

		if (!Chosen)
			return;

		B->bBouncing = true;
		B->bInBounce = false;
		B->BounceKind = Chosen->Kind;
		B->BounceWhere = Chosen->Where;
		B->BounceGoal = Goal;
		B->BounceUntil = Time + 5.f + (float)(Dist2D(Location, Chosen->Where) / 200.0);
		B->BounceTouch = -1.f;
	}

	inline void End(Bot* B, float Time)
	{
		B->bBouncing = B->bInBounce = false;
		B->BlockedSince = B->StuckSince = -1.f;
		B->PathTime = -100.f;
		B->NextBounceTime = Time + RandomRange(20.f, 60.f);
	}

	// Called every frame while our brain drives the bot. True while it's walking to one or flying from it.
	inline bool Tick(Bot* B, float Time, bool bThink)
	{
		if (!B->bBouncing)
			return false;

		auto Location = B->Pawn->GetActorLocation();
		uint8 Mode = Native::GetMovementMode(B->Pawn);

		if (B->bInBounce)
		{
			if ((Mode == 1 && Time - B->BounceTouch > 0.5f) || Time - B->BounceTouch > 45.f || Time < B->BounceTouch)
			{
				static int Logged = 0;

				if (Logged++ < 40)
					LOG_INFO(LogBots, "FishBots: {} landed {:.1f}s and {:.0f} away after its {}.", Stuck::BotName(B), Time - B->BounceTouch,
						(double)Dist2D(Location, B->BounceWhere), KindName(B->BounceKind));

				End(B, Time);
				return false;
			}

			// A launch pad leaves it in freefall. Like after the bus: glide before the ground gets close.
			if (bThink && Native::GetCustomMode(B->Pawn) == Native::Freefall)
			{
				auto Velocity = Native::GetVelocityPtr(B->Pawn);
				FVector Below = Location;
				Below.Z -= 3000;

				if (Velocity && Velocity->Z < 0 && Stuck::Trace(B->Pawn, Location, Below).bHit)
					Native::OpenGlider(B->Pawn);
			}

			MoveTowards(B, B->BounceGoal);
			return true;
		}

		if (B->State == EBotState::Fighting || Time - B->LastHitTime < 1.f || B->SmashActor || Time > B->BounceUntil || B->BounceUntil > Time + 60.f
			|| (bThink && Brain::FindTarget(B, Time)))
		{
			End(B, Time);
			return false;
		}

		auto Velocity = Native::GetVelocityPtr(B->Pawn);

		// Thrown: much faster upwards than a jump.
		if (Dist2D(Location, B->BounceWhere) < 500 && Mode != 1 && Velocity && Velocity->Z > 700)
		{
			static int Logged = 0;
			Worked[B->BounceKind]++;
			B->bInBounce = true;
			B->BounceTouch = Time;

			if (Logged++ < 40)
				LOG_INFO(LogBots, "FishBots: a {} throws {} up (movement mode {} {}, speed {:.0f} up, {:.0f} sideways).", KindName(B->BounceKind), Stuck::BotName(B), (int)Mode,
					(int)Native::GetCustomMode(B->Pawn), (double)Velocity->Z, std::sqrt((double)(Velocity->X * Velocity->X + Velocity->Y * Velocity->Y)));

			return true;
		}

		if (Dist2D(Location, B->BounceWhere) < 120)
		{
			if (B->BounceTouch < 0.f)
				B->BounceTouch = Time;

			if (Time - B->BounceTouch > 1.5f)
			{
				static int Logged = 0;
				Failed[B->BounceKind]++;

				if (Logged++ < 20)
					LOG_INFO(LogBots, "FishBots: {} stands at a {} and nothing happens ({:.0f} above it, movement mode {}).", Stuck::BotName(B), KindName(B->BounceKind),
						(double)(Location.Z - B->BounceWhere.Z), (int)Mode);

				End(B, Time);
				return false;
			}
		}

		MoveTowards(B, B->BounceWhere);
		return true;
	}
}
