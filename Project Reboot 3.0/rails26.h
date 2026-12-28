#pragma once

// 26.30 server: grind rails and ziplines. The server can't follow a player along a rail: 214 times in three seconds it fell off
// and got back on, and each time it corrected the player, which swallowed their jumps (23:35 on 24 December). Until it can, it
// takes the player's word for where they are while they ride, and for a moment after. The same while they swim: the server never
// runs their leap out of the water (12:33 on 25 December). Off with -strictrails.

#include "reboot.h"
#include "hop26.h"
#include "selftest.h"
#include "fishbots.h"
#include "NetDriver.h"
#include "PlayerController.h"
#include "UObjectArray.h"
#include <map>
#include <string>

namespace Rails26
{
	struct FRider
	{
		int Index = -1;
		ULONGLONG LastRide = 0;
		bool bTrusted = false;
		int LastMode = -1;
		bool bZipline = false; // was on a zipline or ascender in this life
	};

	inline bool SetTrust(UObject* Movement, bool bTrust)
	{
		static int IgnoreOffset = Movement->GetOffset("bIgnoreClientMovementErrorChecksAndCorrection", false);
		static int AcceptOffset = Movement->GetOffset("bServerAcceptClientAuthoritativePosition", false);

		if (IgnoreOffset == -1 || AcceptOffset == -1)
			return false;

		static auto IgnoreMask = GetFieldMask(Movement->GetProperty("bIgnoreClientMovementErrorChecksAndCorrection", false));
		static auto AcceptMask = GetFieldMask(Movement->GetProperty("bServerAcceptClientAuthoritativePosition", false));
		Movement->SetBitfieldValue(IgnoreOffset, IgnoreMask, bTrust);
		Movement->SetBitfieldValue(AcceptOffset, AcceptMask, bTrust);
		return true;
	}

	// The object a weak pointer in the movement component stands for.
	inline std::string GetWeakName(UObject* Movement, int Offset)
	{
		int Index = *(int*)((uint8*)Movement + Offset), Serial = *(int*)((uint8*)Movement + Offset + 4);
		auto Item = Index > 0 ? GetItemByIndex(Index) : nullptr;

		if (!Item || !Item->Object)
			return "nothing";

		return Item->SerialNumber == Serial ? ((UObject*)Item->Object)->GetName() : std::string("something gone");
	}

	// The Kinetic Blade's leap (24.40): the server doesn't push the player the way their own game does, and pulled them back 134
	// times in half a minute (27 December). Until when to take each player's word for it, by pawn.
	inline std::map<UObject*, ULONGLONG> BladeUntil;

	// Server: something happens in an ability.
	inline void WatchBlade(UObject* Ability)
	{
		static std::map<UObject*, bool> Known;
		auto Class = (UObject*)Ability->ClassPrivate;
		auto Found = Known.find(Class);

		if (Found == Known.end())
		{
			auto Name = Class->GetName();
			Found = Known.emplace(Class, Name.starts_with("GA_") && Name.find("Katana") != std::string::npos && (Name.find("Technique") != std::string::npos || Name.find("Dash") != std::string::npos)).first;
		}

		if (!Found->second)
			return;

		static FishBots::FnCall GetAvatar("/Script/GameplayAbilities.GameplayAbility.GetAvatarActorFromActorInfo");

		if (auto Pawn = GetAvatar.IsValid() && GetAvatar.Reset().Call(Ability) ? GetAvatar.Get<UObject*>("ReturnValue", nullptr) : nullptr)
			BladeUntil[Pawn] = GetTickCount64() + 1500;
	}

	// Builds whose numbers nobody checked: the kinds of movement where the server can't follow, by the game's own names for them.
	inline const std::map<int, std::string>& GetRidingModes()
	{
		static auto Modes = [] {
			std::map<int, std::string> Found;
			std::string All;

			if (auto Enum = FindObject<UEnum>("/Script/FortniteGame.EFortCustomMovement"))
			{
				for (auto& [Name, Value] : Enum->GetAll())
				{
					All += std::format(" {}={}", Name, Value);

					for (auto Part : { "Zip", "Grind", "Swim", "Slid" })
					{
						if (Name.contains(Part))
							Found[(int)Value] = Name;
					}
				}
			}

			LOG_INFO(LogDev, "Rails: kinds of movement:{}; trusting {} of them.", All.empty() ? " unknown" : All, Found.size());
			return Found;
		}();

		return Modes;
	}

	// Every frame.
	inline void Tick(UNetDriver* Driver)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-strictrails") != std::string::npos;
		static std::map<UObject*, FRider> Riders;

		if (!HasServerFixes())
			return;

		static bool b2630 = RvaOnBuild(26.30, 1) != 0;
		static bool bModesKnown = b2630 || RvaOnBuild(25.30, 1) || RvaOnBuild(27.11, 1); // the numbers below, the same on all three. (24.40 has other ones.)

		if (bModesKnown)
			Hop26::TickLeap();

		if (bOff)
			return;

		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? Connections.at(i)->GetPlayerController() : nullptr;
			auto Pawn = Controller ? (UObject*)Controller->GetPawn() : nullptr;
			auto Movement = Pawn ? Hop26::GetMovement(Pawn) : nullptr;

			if (!Movement)
				continue;

			auto& Rider = Riders[Pawn];

			if (Rider.Index != Pawn->InternalIndex)
			{
				Rider = {};
				Rider.Index = Pawn->InternalIndex;
			}

			int Mode = Hop26::ReadCustomMode(Pawn);
			auto Blade = BladeUntil.find(Pawn);
			bool bBlade = Blade != BladeUntil.end() && GetTickCount64() < Blade->second;
			bool bNamed = !bModesKnown && Mode != -1 && GetRidingModes().contains(Mode);
			bool bRiding = bBlade || bNamed || bModesKnown && (Mode == 8 || Mode == 9 || Mode == 10 || Mode == 12 || Mode == 17 && !b2630); // zipline, zipline on a spline, rail, water, slide
			static FLogBudget Budget{ 30 };

			if (bRiding)
			{
				Rider.LastRide = GetTickCount64();
				Rider.bZipline |= bModesKnown && (Mode == 8 || Mode == 9) || bNamed && GetRidingModes().at(Mode).contains("Zip");

				if (!Rider.bTrusted)
				{
					Rider.bTrusted = true;
					bool bSet = SetTrust(Movement, true);

					if (Budget.Take())
					{
						LOG_INFO(LogDev, "Rails: {} {} in mode {}, trusting its position {}, on {} and {}.", Pawn->GetName(), bBlade ? "leaps with its blade" : "rides", Mode, bSet,
							b2630 ? GetWeakName(Movement, 0xA60) : "?", b2630 ? GetWeakName(Movement, 0xA68) : "?");
					}
				}
			}
			else if (Rider.bTrusted && GetTickCount64() > Rider.LastRide + 1500)
			{
				// After an ascender ride the server corrected every step of the player for the rest of their life (25.30, 13:00 on 27
				// December). What is left different isn't known, so go on trusting them, and write down both sides ("Speeds" lines).
				if (Rider.bZipline)
				{
					Rider.bZipline = false; // only write it once
					Rider.LastRide = ~0ull >> 1; // until the next body

					if (Budget.Take())
						LOG_INFO(LogDev, "Rails: {} was on a zipline, still trusting its position. Speeds on the server:{}.", Pawn->GetName(), SelfTest::DescribeSpeeds(Pawn));

					continue;
				}

				Rider.bTrusted = false;
				SetTrust(Movement, false);

				if (Budget.Take())
					LOG_INFO(LogDev, "Rails: {} is off.", Pawn->GetName());
			}
		}
	}
}
