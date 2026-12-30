#pragma once

// console.dll (client) self-test, started with F9 or the "selftest" command. Runs a fixed sequence of basic actions
// on the local player and logs "[SelfTest] PASS/FAIL ..." lines plus one summary line to console.log.
// Also polls a command file (%TEMP%\FishMP\cmd.txt) so a remote helper can run console commands or the self-test
// without anyone touching the keyboard; each line is run once and the file is then deleted.

#include "reboot.h"
#include "ActorComponent.h"
#include "emotejump26.h"
#include "GameplayAbilitySpec.h"
#include "hop26.h"
#include "KismetSystemLibrary.h"
#include "GameplayStatics.h"
#include "UObjectArray.h"
#include <vector>
#include <string>
#include <functional>
#include <map>
#include <sstream>
#include <string_view>
#include <fstream>
#include <filesystem>

namespace SelfTest
{
	inline UObject* GameViewport = nullptr;

	// ---- Small reflection helpers -------------------------------------------------------------------------------

	// Is this still an object of the game? While a map loads, the local player keeps pointing at the last map's player, whose
	// memory is already freed or used for something else. Crashed at 02:31 on 2026-12-25.
	inline bool IsLive(UObject* Object)
	{
		__try
		{
			if (!Object || !Object->ClassPrivate)
				return false;

			// Without the list: at least its class has to look like an object with a class too.
			if (!ChunkedObjects && !UnchunkedObjects)
				return ((UObject*)Object->ClassPrivate)->ClassPrivate && *(void**)((UObject*)Object->ClassPrivate)->ClassPrivate;

			return GetObjectByIndex(Object->InternalIndex) == Object;
		}
		__except (1)
		{
			return false;
		}
	}

	// Is the list of objects the right one? Looks up an object that always exists.
	inline bool CheckObjectList()
	{
		return (ChunkedObjects || UnchunkedObjects) && IsLive((UObject*)FindObject<UClass>(L"/Script/CoreUObject.Object"));
	}

	inline UObject* GetObjectProp(UObject* Object, const std::string& Name)
	{
		if (!IsLive(Object))
			return nullptr;

		int Offset = Object->GetOffset(Name, false);
		auto Value = Offset == -1 ? nullptr : Object->Get<UObject*>(Offset);
		return IsLive(Value) ? Value : nullptr;
	}

	struct Params
	{
		std::string Path;
		UFunction* Fn = nullptr;
		std::vector<uint8> Data;

		Params(const std::string& InPath) : Path(InPath)
		{
			Fn = FindObject<UFunction>(InPath);

			if (Fn)
				Data.resize(((UStruct*)Fn)->GetPropertiesSize() + 32, 0);
		}

		template <typename T>
		Params& Set(const std::string& Name, const T& Value)
		{
			int Offset = Fn ? FindOffsetStruct(Path, Name, false) : -1;

			if (Offset != -1 && Offset + sizeof(T) <= Data.size())
				*(T*)(Data.data() + Offset) = Value;

			return *this;
		}

		template <typename T>
		T Get(const std::string& Name, T Default = T())
		{
			int Offset = Fn ? FindOffsetStruct(Path, Name, false) : -1;
			return Offset == -1 || Offset + sizeof(T) > Data.size() ? Default : *(T*)(Data.data() + Offset);
		}

		bool Call(UObject* Object)
		{
			if (!Fn || !Object)
				return false;

			Object->ProcessEvent(Fn, Data.data());
			return true;
		}
	};

	inline UObject* GetLocalPC()
	{
		auto LocalPlayer = GetLocalPlayer();
		return LocalPlayer ? GetObjectProp(LocalPlayer, "PlayerController") : nullptr;
	}

	inline UObject* GetLocalPawn()
	{
		auto PC = GetLocalPC();
		auto Pawn = GetObjectProp(PC, "AcknowledgedPawn");
		return Pawn ? Pawn : GetObjectProp(PC, "Pawn");
	}

	struct Loc3 { double X = 0, Y = 0, Z = 0; };

	// console.dll is built once for all versions, so read K2_GetActorLocation's result as doubles on UE5 builds.
	inline Loc3 GetLocation(UObject* Actor)
	{
		Loc3 Result;
		Params P("/Script/Engine.Actor.K2_GetActorLocation");

		if (!Actor || !P.Call(Actor))
			return Result;

		int Offset = FindOffsetStruct(P.Path, "ReturnValue", false);

		if (Offset == -1)
			return Result;

		auto Base = P.Data.data() + Offset;

		if (Fortnite_Version >= 20)
			Result = { ((double*)Base)[0], ((double*)Base)[1], ((double*)Base)[2] };
		else
			Result = { ((float*)Base)[0], ((float*)Base)[1], ((float*)Base)[2] };

		return Result;
	}

	inline uint8 GetMovementMode(UObject* Pawn)
	{
		auto Movement = GetObjectProp(Pawn, "CharacterMovement");
		int Offset = Movement ? Movement->GetOffset("MovementMode", false) : -1;
		return Offset == -1 ? 0 : Movement->Get<uint8>(Offset);
	}

	inline UObject* GetASC()
	{
		auto PC = GetLocalPC();
		auto PlayerState = GetObjectProp(PC, "PlayerState");
		return GetObjectProp(PlayerState, "AbilitySystemComponent");
	}

	struct SpecInfo { std::string Name; void* Spec = nullptr; int Handle = -1; };

	inline std::vector<SpecInfo> GetAbilities()
	{
		std::vector<SpecInfo> Result;
		auto ASC = GetASC();

		if (!ASC)
			return Result;

		static int ContainerOffset = ASC->GetOffset("ActivatableAbilities", false);
		static int ItemsOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpecContainer", "Items", false);
		static auto SpecStruct = FindObject<UStruct>(L"/Script/GameplayAbilities.GameplayAbilitySpec");
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		static int HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle", false);

		if (ContainerOffset == -1 || ItemsOffset == -1 || !SpecStruct || AbilityOffset == -1 || HandleOffset == -1)
			return Result;

		int SpecSize = SpecStruct->GetPropertiesSize();
		auto& Items = *(TArray<uint8>*)(__int64(ASC) + ContainerOffset + ItemsOffset);

		for (int i = 0; i < Items.Num(); ++i)
		{
			auto Spec = (uint8*)Items.Data + (size_t)i * SpecSize;
			auto Ability = *(UObject**)(Spec + AbilityOffset);
			Result.push_back({ Ability ? Ability->GetName() : "null", Spec, *(int*)(Spec + HandleOffset) });
		}

		return Result;
	}

	inline SpecInfo FindAbility(const std::string& Part)
	{
		for (auto& Info : GetAbilities())
		{
			if (Info.Name.find(Part) != std::string::npos)
				return Info;
		}

		return {};
	}

	inline bool TryActivate(const SpecInfo& Info)
	{
		if (!Info.Spec)
			return false;

		Params P("/Script/GameplayAbilities.AbilitySystemComponent.TryActivateAbility");
		P.Set("AbilityToActivate", Info.Handle).Set("bAllowRemoteActivation", true).Call(GetASC());
		return P.Get<bool>("ReturnValue", false);
	}

	inline void Command(const std::wstring& Cmd)
	{
		UKismetSystemLibrary::ExecuteConsoleCommand(GameViewport, Cmd.c_str(), nullptr);
	}

	// ---- State dump (F10) -------------------------------------------------------------------------------------
	// For when actions lock up: what the client thinks is in hand, which tags it owns, what's active.
	inline void DumpState()
	{
		auto Pawn = GetLocalPawn();
		auto Weapon = GetObjectProp(Pawn, "CurrentWeapon");
		auto Loc = GetLocation(Pawn);

		Params CanJump("/Script/Engine.Character.CanJump");
		CanJump.Call(Pawn);

		LOG_INFO(LogInit, "[State] pawn {} at ({:.0f}, {:.0f}, {:.0f}), movement mode {}, CanJump {}, weapon {}", Pawn ? Pawn->GetName() : "none",
			Loc.X, Loc.Y, Loc.Z, GetMovementMode(Pawn), CanJump.Get<bool>("ReturnValue", false), Weapon ? Weapon->GetName() : "none");

		std::string Active;

		{
			auto ASC = GetASC();
			static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

			for (auto& A : GetAbilities())
			{
				if (ActiveCountOffset != -1 && *((uint8*)A.Spec + ActiveCountOffset) > 0)
					Active += (Active.empty() ? "" : ", ") + A.Name;
			}
		}

		LOG_INFO(LogInit, "[State] active abilities: {}", Active.empty() ? "none" : Active);

		// Owned tags were read here, but the returned container held garbage names and one crashed the game; removed.

	}

	// ---- The test sequence --------------------------------------------------------------------------------------

	struct Step
	{
		std::string Name;
		float Delay; // seconds to wait after Start before Check
		std::function<void()> Start;
		std::function<int()> Check; // 1 pass, 0 fail, -1 skipped
		std::string Detail;
	};

	// SEH-guarded. Nothing with a destructor may live in this frame.
	inline bool TryRefreshAbilitySystem(void(__fastcall* Fn)(UObject*), UObject* Pawn)
	{
		__try
		{
			Fn(Pawn);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline bool ReadBit(UObject* Object, const char* Name);

	// What decides how fast a character moves, to compare the server with the player's game.
	inline std::string DescribeSpeeds(UObject* Pawn)
	{
		auto Movement = Hop26::GetMovement(Pawn);

		if (!Movement)
			return " none";

		Params MaxSpeed("/Script/Engine.MovementComponent.GetMaxSpeed");
		MaxSpeed.Call(Movement);
		auto Text = std::format(" at most {:.1f}, mode {} custom {}", MaxSpeed.Get<float>("ReturnValue", -1.f), (int)GetMovementMode(Pawn), Hop26::ReadCustomMode(Pawn));

		for (auto Name : { "MaxWalkSpeed", "MaxAcceleration", "BrakingDecelerationWalking", "GroundFriction", "GravityScale", "WalkSpeed", "RunSpeed", "SprintSpeed", "SpeedMultiplier", "MaxStepHeight" })
		{
			if (int Offset = Movement->GetOffset(Name, false); Offset != -1)
				Text += std::format(", {} {:.2f}", Name, Movement->Get<float>(Offset));
		}

		for (auto Name : { "bIgnoreClientMovementErrorChecksAndCorrection", "bServerAcceptClientAuthoritativePosition", "bIsCrouched" })
			Text += std::format(", {} {}", Name, ReadBit(Name[1] == 'I' && Name[2] == 's' ? Pawn : Movement, Name));

		return Text;
	}

	// 25.30: after a launch pad Space does nothing in the air (04:55 on 27 December). When a press didn't open the glider, press the
	// jump key for the game ourselves; and when that does nothing either, take away what its check trips over and press again.
	inline void TickRedeploy(UObject* Pawn, bool bPressed, bool bOpen)
	{
		static auto PressJump = (void(__fastcall*)(UObject*))RvaOnBuild(25.30, 0x9899AE4); // the pawn's own handler for the jump key
		static ULONGLONG At = 0;
		static int Step = 0;
		static UObject* For = nullptr;
		static FLogBudget Budget{ 40 };
		constexpr int SkydivingByte = 0x1DAC; // the check wants it set, and nothing by name sets it

		if (!PressJump)
			return;

		if (bPressed && !bOpen)
		{
			At = GetTickCount64() + 300; // the game goes first
			Step = 0;
			For = Pawn;
		}

		if (!At || GetTickCount64() < At)
			return;

		bool bLate = GetTickCount64() - At > 1000; // landed in between
		At = 0;

		if (bLate)
			return;

		if (For != Pawn || bOpen)
		{
			if (Step && Budget.Take())
				LOG_INFO(LogInit, "[Glider] opened after step {}.", Step);

			return;
		}

		auto Raw = (uint8*)Pawn;
		auto Before = std::format("{:02x} {:02x} {:02x} {:02x}, waiting {}", Raw[SkydivingByte], Raw[SkydivingByte + 1], Raw[SkydivingByte + 2], Raw[0x3DAD], (int)Raw[0x3810]);
		++Step;

		if (Step == 2)
		{
			Raw[SkydivingByte] = 1;

			for (auto Name : { "bLocalIsParachuteForcedOpen", "bLocalInGliderRedeploy" })
			{
				if (int Offset = Pawn->GetOffset(Name, false); Offset != -1)
					Pawn->SetBitfieldValue(Offset, GetFieldMask(Pawn->GetProperty(Name, false)), false);
			}
		}

		if (Step <= 2)
		{
			bool bRan = TryRefreshAbilitySystem(PressJump, Pawn);

			if (Budget.Take())
				LOG_INFO(LogInit, "[Glider] still closed (state {}): {} (try {}).", Before, bRan ? "pressed the game's jump key ourselves" : "the game's jump key crashed", Step);

			At = GetTickCount64() + 250;
		}
		else if (Budget.Take())
			LOG_INFO(LogInit, "[Glider] won't open (state {}).", Before);
	}

	// 26.30: Space won't open the glider early. The game's check needs the pawn's cached ability system component,
	// which it copies from the PlayerState and leaves null if the pawn got here first (ours spawns at the bus jump).
	// While falling: ask the game to copy it again if it is missing, and log what the check sees on each Space press.
	inline void TickGlider()
	{
		static bool bSpaceWasDown = false;
		bool bSpace = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
		bool bPressed = bSpace && !bSpaceWasDown;
		bSpaceWasDown = bSpace;

		if (!HasServerFixes())
			return;

		static bool b2630 = std::abs(Fortnite_Version - 26.30) < 0.001; // the only one whose numbers below are known
		auto Pawn = GetLocalPawn();
		static int SkydivingOffset = -1, ParachuteOffset = -1, ASCOffset = -1;
		static uint8 SkydivingMask = 0, ParachuteMask = 0;

		if (!Pawn)
			return;

		if (SkydivingOffset == -1)
		{
			int Offset = Pawn->GetOffset("bIsSkydiving", false);
			ParachuteOffset = Pawn->GetOffset("bIsParachuteOpen", false);
			ASCOffset = Pawn->GetOffset("AbilitySystemComponent", false);

			if (Offset == -1 || ParachuteOffset == -1) // not a Fortnite pawn (yet)
				return;

			SkydivingMask = GetFieldMask(Pawn->GetProperty("bIsSkydiving", false));
			ParachuteMask = GetFieldMask(Pawn->GetProperty("bIsParachuteOpen", false));
			SkydivingOffset = Offset;
		}

		// The spectator pawn has none of these fields.
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (!FortPawnClass || !Pawn->IsA(FortPawnClass) || !Pawn->ReadBitfieldValue(SkydivingOffset, SkydivingMask))
			return;

		if (ASCOffset == -1 && b2630)
			ASCOffset = 0x12a0;

		auto GetPawnASC = [&] { return ASCOffset != -1 ? Pawn->Get<UObject*>(ASCOffset) : nullptr; };

		auto PlayerState = GetObjectProp(Pawn, "PlayerState");
		auto StateASC = GetObjectProp(PlayerState, "AbilitySystemComponent");
		static UObject* LastRefreshed = nullptr;

		if (b2630 && !GetPawnASC() && StateASC && LastRefreshed != Pawn)
		{
			LastRefreshed = Pawn;
			bool bRan = TryRefreshAbilitySystem((void(__fastcall*)(UObject*))(__int64(GetModuleHandleW(0)) + 0x1DD2770), Pawn);
			LOG_INFO(LogInit, "[Glider] the pawn had no ability system, refresh {}: now {}.", bRan ? "ran" : "crashed", Pawn->Get<UObject*>(ASCOffset) ? "set" : "still null");
		}

		if (bPressed)
		{
			LOG_INFO(LogInit, "[Glider] Space while skydiving: pawn {}, PlayerState {}, its ability system {}, the pawn's {}, parachute open {}, movement mode {}, movement modifiers {}.",
				Pawn->GetName(), PlayerState ? "set" : "null", StateASC ? "set" : "null", ASCOffset == -1 ? "unknown" : GetPawnASC() ? "set" : "null",
				Pawn->ReadBitfieldValue(ParachuteOffset, ParachuteMask), (int)GetMovementMode(Pawn), b2630 ? Pawn->Get<int>(0xa58) : -1);
		}

		TickRedeploy(Pawn, bPressed, Pawn->ReadBitfieldValue(ParachuteOffset, ParachuteMask));
	}

	inline bool ReadBit(UObject* Object, const char* Name)
	{
		int Offset = Object ? Object->GetOffset(Name, false) : -1;
		return Offset != -1 && Object->ReadBitfieldValue(Offset, GetFieldMask(Object->GetProperty(Name, false)));
	}

	// Logs every death that reaches this client, to compare with the server's "kill feed:" lines.
	inline void WatchDeaths(UObject* Object, UFunction* Function)
	{
		static auto OnRep = FindObject<UFunction>(L"/Script/FortniteGame.FortPlayerStateAthena.OnRep_DeathInfo");
		static int Logged = 0;

		if (!OnRep || Function != OnRep || !Object || Logged >= 200)
			return;

		static int InfoOffset = Object->GetOffset("DeathInfo", false);
		static int NameOffset = Object->GetOffset("PlayerNamePrivate", false);
		static int CauseOffset = FindOffsetStruct("/Script/FortniteGame.DeathInfo", "DeathCause", false);
		static int FinisherOffset = FindOffsetStruct("/Script/FortniteGame.DeathInfo", "FinisherOrDowner", false);
		static int InitializedOffset = FindOffsetStruct("/Script/FortniteGame.DeathInfo", "bInitialized", false);
		static int TagsOffset = FindOffsetStruct("/Script/FortniteGame.DeathInfo", "DeathTags", false);

		if (InfoOffset == -1 || NameOffset == -1 || CauseOffset == -1 || FinisherOffset == -1 || InitializedOffset == -1 || TagsOffset == -1)
			return;

		Logged++;
		auto Info = (uint8*)Object + InfoOffset;
		auto Name = Object->Get<FString>(NameOffset).Data.Data;
		LOG_INFO(LogInit, "[KillFeed] {}: cause {}, by object {}{}, filled in {}, {} tags.", Name ? std::string(Name, Name + wcslen(Name)) : "?", (int)Info[CauseOffset],
			*(int*)(Info + FinisherOffset), *(int*)(Info + FinisherOffset) == Object->InternalIndex ? " (itself)" : "", Info[InitializedOffset] != 0, *(int*)(Info + TagsOffset + 8));
	}

	// Bots' health as our server tells it to players who are out (fishbots_health.h): name -> health, shield.
	inline std::map<std::string, std::pair<int, int>> ToldHealth;

	// True when the message was ours, so it isn't shown.
	inline bool OnClientMessage(const wchar_t* Text)
	{
		constexpr std::wstring_view Tag = L"FishMPHealth";

		if (!Text || std::wstring_view(Text).substr(0, Tag.size()) != Tag)
			return false;

		std::string Line;
		std::istringstream Lines(std::string(Text, Text + wcslen(Text)));

		while (std::getline(Lines, Line))
		{
			auto First = Line.find('\t'), Second = First == std::string::npos ? First : Line.find('\t', First + 1);

			if (Second != std::string::npos)
				ToldHealth[Line.substr(0, First)] = { atoi(Line.c_str() + First + 1), atoi(Line.c_str() + Second + 1) };
		}

		static bool bLogged = false;

		if (!bLogged)
		{
			bLogged = true;
			LOG_INFO(LogInit, "[Spectate] the server told us the health of {} bots.", ToldHealth.size());
		}

		return true;
	}

	// SEH-guarded. Nothing with a destructor may live in this frame.
	inline bool TryCallOnRep(UObject* Object, UFunction* Function)
	{
		__try
		{
			Object->ProcessEvent(Function);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	// Sets one number of a health set like an update from the server would. Returns true when it changed.
	inline bool SetAttribute(UObject* Set, const char* Name, float Value)
	{
		int Offset = Set->GetOffset(Name, false);

		if (Offset == -1 || Set->Get<float>(Offset + 0xC) == Value)
			return false;

		Set->Get<float>(Offset + 0x8) = Value; // FGameplayAttributeData: BaseValue, CurrentValue
		Set->Get<float>(Offset + 0xC) = Value;

		// Tells the health bar.
		if (auto OnRep = Set->FindFunction(std::string("OnRep_") + Name); OnRep && !TryCallOnRep(Set, OnRep))
			LOG_WARN(LogInit, "[Spectate] OnRep_{} crashed.", Name);

		return true;
	}

	// 24.40 to 26.30: a spectated bot shows 1 health and no name. A pawn reads its health through a copy of its PlayerState's health
	// set, and reads 1 without it (see TickGlider for the same problem with the ability system). Once a second, for the
	// pawn being watched: make the missing copy, and log what this client knows about the bot.
	inline void TickSpectate()
	{
		static ULONGLONG NextCheck = 0;
		static UObject* LastTarget = nullptr;
		static int Tries = 0, Logged = 0;
		static std::string LastState;

		static const auto LinkFn = RvaOnBuild(26.30, 0x1DD2770) | RvaOnBuild(25.30, 0x15F2A94) | RvaOnBuild(24.40, 0x1430D3C);
		static const auto PlayerLinkFn = RvaOnBuild(26.30, 0x1E00C20) | RvaOnBuild(25.30, 0x13910D0) | RvaOnBuild(24.40, 0x19F1424);
		static const auto SyncFn = RvaOnBuild(26.30, 0x1A345EC) | RvaOnBuild(25.30, 0x188BEF8); // not known on 24.40
		static const int LinkSlot = Fortnite_Version < 25 ? 0x1500 : Fortnite_Version < 26 ? 0x1518 : 0x1528;

		if (!LinkFn || GetTickCount64() < NextCheck)
			return;

		NextCheck = GetTickCount64() + 1000;

		auto PC = GetLocalPC();
		Params ViewTarget("/Script/Engine.Controller.GetViewTarget");

		if (!PC || !ViewTarget.Call(PC))
			return;

		auto Target = ViewTarget.Get<UObject*>("ReturnValue", nullptr);
		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawnAthena");

		if (!Target || Target == GetLocalPawn() || !PawnClass || !Target->IsA(PawnClass))
			return;

		if (Target != LastTarget)
		{
			LastTarget = Target;
			LastState.clear();
			Tries = 0;
		}

		auto PlayerState = GetObjectProp(Target, "PlayerState");
		auto StateASC = GetObjectProp(PlayerState, "AbilitySystemComponent");

		// The numbers our server told us, before linking: that only works with a real health.
		if (auto HealthSet = GetObjectProp(Target, "HealthSet"); HealthSet && PlayerState)
		{
			Params GetName("/Script/Engine.PlayerState.GetPlayerName");
			auto Text = GetName.Call(PlayerState) ? GetName.Get<FString>("ReturnValue") : FString();
			auto Told = Text.Data.Data ? ToldHealth.find(Text.ToString()) : ToldHealth.end();

			if (Told != ToldHealth.end())
			{
				SetAttribute(HealthSet, "MaxHealth", 100.f);
				SetAttribute(HealthSet, "MaxShield", 100.f);
				bool bChanged = SetAttribute(HealthSet, "Health", (float)Told->second.first);
				bChanged |= SetAttribute(HealthSet, "CurrentShield", (float)Told->second.second);

				if (bChanged && Tries >= 5 && !ReadBit(Target, "bHealthSynced"))
					Tries = 0; // It had given up before the numbers came.
			}
		}

		bool bLinked = GetObjectProp(Target, "HealthSet") && ReadBit(Target, "bHealthSynced");

		// The game's own function for it, a virtual one; only the two versions we know.
		auto Fn = Target->VFTable[LinkSlot / 8];

		if (!bLinked && StateASC && Tries < 5 && ((uint64)Fn == LinkFn || (uint64)Fn == PlayerLinkFn))
		{
			Tries++;
			bool bRan = TryRefreshAbilitySystem((void(__fastcall*)(UObject*))Fn, Target);

			// It stops early when the pawn already has its ability system, before the step that marks the health as synced.
			// Only do that step once the bot's real health has arrived.
			auto HealthSet = GetObjectProp(Target, "HealthSet");
			int HealthOffset = HealthSet ? HealthSet->GetOffset("Health", false) : -1;
			float Received = HealthOffset != -1 ? HealthSet->Get<float>(HealthOffset + 0xC) : -1.f; // FGameplayAttributeData::CurrentValue

			if (HealthSet && !ReadBit(Target, "bHealthSynced") && Received > 0.f)
			{
				bool bSynced = SyncFn && TryRefreshAbilitySystem((void(__fastcall*)(UObject*))SyncFn, Target);
				LOG_INFO(LogInit, "[Spectate] the game's sync step {}, synced {}.", bSynced ? "ran" : SyncFn ? "crashed" : "isn't known here", ReadBit(Target, "bHealthSynced"));

				int SyncedOffset = Target->GetOffset("bHealthSynced", false);

				if (SyncedOffset != -1 && !ReadBit(Target, "bHealthSynced"))
					Target->SetBitfieldValue(SyncedOffset, GetFieldMask(Target->GetProperty("bHealthSynced", false)), true);
			}

			LOG_INFO(LogInit, "[Spectate] health received from the server: {:.0f}.", Received);
			bLinked = GetObjectProp(Target, "HealthSet") && ReadBit(Target, "bHealthSynced");
			LOG_INFO(LogInit, "[Spectate] {} wasn't linked to its health, linking {}: {}.", Target->GetName(), bRan ? "ran" : "crashed", bLinked ? "linked now" : "still not");
		}

		if (Logged >= 60)
			return;

		Params Health("/Script/FortniteGame.FortPawn.GetHealth"), Name("/Script/Engine.PlayerState.GetPlayerName");
		std::string NameText = "no PlayerState";

		if (PlayerState && Name.Call(PlayerState))
		{
			auto Text = Name.Get<FString>("ReturnValue");
			NameText = Text.Data.Data ? Text.ToString() : "blank";
		}

		auto State = std::format("PlayerState {}, name '{}', bot {}, ability system {}, health set {}, synced {}, health {:.0f}", PlayerState ? "yes" : "NO", NameText,
			ReadBit(PlayerState, "bIsABot"), StateASC ? "yes" : "NO", GetObjectProp(Target, "HealthSet") ? "yes" : "NO", ReadBit(Target, "bHealthSynced"),
			Health.Call(Target) ? Health.Get<float>("ReturnValue", -1.f) : -1.f);

		if (State == LastState)
			return;

		LastState = State;
		Logged++;
		LOG_INFO(LogInit, "[Spectate] {}: {}.", Target->GetName(), State);
	}

	// How smoothly the spectated player moves and turns on this screen, one line every 5 seconds. Called very often; looks at
	// most once every 8 ms.
	inline void WatchSpectateMotion()
	{
		// This version's vectors hold doubles, but FVector holds floats in the client's part of the DLL.
		struct FDoubles { double X = 0, Y = 0, Z = 0; }; // Or pitch, yaw, roll.
		static ULONGLONG LastLook = 0, WindowStart = 0, LastMove = 0;
		static UObject* Watched = nullptr;
		static int WatchedIndex = -1;
		static int Looks = 0, Moves = 0, Back = 0, ViewChanges = 0, Logged = 0;
		static ULONGLONG LongestGap = 0;
		static double BiggestStep = 0, BiggestTurn = 0, BiggestViewTurn = 0;
		static FDoubles LastAt, LastStep;
		static double LastYaw = 0, LastViewYaw = 0;
		auto Time = GetTickCount64();

		if (Fortnite_Version < 26 || Logged >= 120 || Time - LastLook < 8)
			return;

		LastLook = Time;

		// Who is being watched, once a second.
		static ULONGLONG NextSearch = 0;
		static UObject* PC = nullptr;

		if (Time >= NextSearch)
		{
			NextSearch = Time + 1000;
			PC = GetLocalPC();
			Params ViewTarget("/Script/Engine.Controller.GetViewTarget");
			auto Target = PC && ViewTarget.Call(PC) ? ViewTarget.Get<UObject*>("ReturnValue", nullptr) : nullptr;
			static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPlayerPawnAthena");

			if (!Target || Target == GetLocalPawn() || !PawnClass || !Target->IsA(PawnClass))
				Target = nullptr;

			if (Target != Watched)
			{
				Watched = Target;
				WatchedIndex = Target ? Target->InternalIndex : -1;
				WindowStart = 0;
			}
		}

		if (!Watched || !PC || GetObjectByIndex(WatchedIndex) != Watched)
			return;

		static int RootOffset = Watched->GetOffset("RootComponent", false);
		auto Root = RootOffset == -1 ? nullptr : Watched->Get<UObject*>(RootOffset);

		if (!Root)
			return;

		static int LocationOffset = Root->GetOffset("RelativeLocation", false), RotationOffset = Root->GetOffset("RelativeRotation", false);
		static int ViewOffset = PC->GetOffset("TargetViewRotation", false);

		if (LocationOffset == -1 || RotationOffset == -1 || ViewOffset == -1)
			return;

		auto At = Root->Get<FDoubles>(LocationOffset);
		double Yaw = Root->Get<FDoubles>(RotationOffset).Y, ViewYaw = PC->Get<FDoubles>(ViewOffset).Y;
		auto Turn = [](double From, double To) { return std::abs(std::remainder(To - From, 360.0)); };

		if (WindowStart == 0)
		{
			WindowStart = LastMove = Time;
			Looks = Moves = Back = ViewChanges = 0;
			LongestGap = 0;
			BiggestStep = BiggestTurn = BiggestViewTurn = 0;
			LastStep = {};
		}
		else
		{
			FDoubles Step{ At.X - LastAt.X, At.Y - LastAt.Y, 0 };
			double Length = std::sqrt(Step.X * Step.X + Step.Y * Step.Y);
			Looks++;

			if (Length > 0.5)
			{
				Moves++;
				BiggestStep = (std::max)(BiggestStep, Length);

				if (Time - LastMove < 500) // Longer than that it was standing.
					LongestGap = (std::max)(LongestGap, Time - LastMove);

				LastMove = Time;

				if (Step.X * LastStep.X + Step.Y * LastStep.Y < 0) // Pulled back.
					Back++;

				LastStep = Step;
			}

			BiggestTurn = (std::max)(BiggestTurn, Turn(LastYaw, Yaw));

			if (ViewYaw != LastViewYaw)
				ViewChanges++;

			BiggestViewTurn = (std::max)(BiggestViewTurn, Turn(LastViewYaw, ViewYaw));
		}

		LastAt = At;
		LastYaw = Yaw;
		LastViewYaw = ViewYaw;

		if (Time - WindowStart >= 5000)
		{
			Logged++;
			LOG_INFO(LogInit, "[Spectate] motion: {} looks, moved in {}, longest pause between moves {} ms, pulled back {} times, biggest step {:.0f}, biggest body turn {:.1f}, "
				"view changed {} times by at most {:.1f}.", Looks, Moves, LongestGap, Back, BiggestStep, BiggestTurn, ViewChanges, BiggestViewTurn);
			WindowStart = 0;
		}
	}

	// How often the local player's ability system has each of the tags in one of an ability's tag lists, as "Tag=count".
	inline std::string DescribeTags(UObject* Ability, const char* ListName)
	{
		static auto TagStruct = FindObject<UStruct>(L"/Script/GameplayTags.GameplayTag");
		int Offset = Ability ? Ability->GetOffset(ListName, false) : -1;
		int Size = TagStruct ? TagStruct->GetPropertiesSize() : 0;

		if (Offset == -1 || Size < 4 || Size > (int)sizeof(FName))
			return "unreadable";

		auto& Tags = Ability->Get<TArray<uint8>>(Offset); // FGameplayTagContainer starts with its tag array.
		std::string Result;

		for (int i = 0; i < Tags.Num() && i < 64; ++i)
		{
			FName Tag; // 4 or 8 bytes in the game, depending on the build.
			memcpy(&Tag, (uint8*)Tags.Data + (size_t)i * Size, Size);

			Params Count("/Script/GameplayAbilities.AbilitySystemComponent.GetGameplayTagCount");
			int TagOffset = Count.Fn ? FindOffsetStruct(Count.Path, "GameplayTag", false) : -1;

			if (TagOffset != -1)
				memcpy(Count.Data.data() + TagOffset, &Tag, Size);

			bool bCounted = TagOffset != -1 && Count.Call(GetASC());
			Result += (Result.empty() ? "" : ", ") + Tag.ToString() + "=" + (bCounted ? std::to_string(Count.Get<int>("ReturnValue", -1)) : std::string("?"));
		}

		return Result.empty() ? "none" : Result;
	}

	// 26.30: while the pawn counts a running emote (+0xeb0), the emote's own rules decide whether it may jump. The count
	// can stay up after the emote's ability has ended, and then the player can't jump until they get a new pawn.
	inline void TickEmoteLock()
	{
		static ULONGLONG Since = 0, NextCheck = 0;
		static int Logged = 0;
		auto Time = GetTickCount64();

		if (std::abs(Fortnite_Version - 26.30) > 0.001 || Time < NextCheck)
			return;

		NextCheck = Time + 50;

		auto Pawn = GetLocalPawn();
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (!Pawn || !FortPawnClass || !Pawn->IsA(FortPawnClass))
		{
			Since = 0;
			return;
		}

		int& Emotes = Pawn->Get<int>(0xeb0);

		if (Emotes <= 0 || Emotes > 16) // Anything else isn't a count.
		{
			Since = 0;
			return;
		}

		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

		if (ActiveCountOffset == -1)
			return;

		for (auto& Info : GetAbilities())
		{
			if (Info.Name.find("Emote") != std::string::npos && *((uint8*)Info.Spec + ActiveCountOffset) > 0)
			{
				Since = 0;
				return;
			}
		}

		if (!Since)
			Since = Time;

		if (Time - Since < 300) // Give the game time to finish the emote itself.
			return;

		if (Logged++ < 20)
			LOG_INFO(LogInit, "[Emote] the emote has ended but the pawn still counts {}; cleared, so jumping works again.", Emotes);

		Emotes = 0;
		Since = 0;
		EmoteJump26::Reset(Pawn, "the emote ended");
	}

	inline bool IsEmoteRunning = false; // the player's own emote ability, kept up to date by TickEmoteWatch

	// 26.30: the emote's ability runs for about a second and nothing plays. Log what its animation and the player's keys do
	// in that time, to see which of the two ends it.
	inline void TickEmoteWatch()
	{
		static ULONGLONG NextCheck = 0, Started = 0;
		static int Watched = 0;
		static std::string LastState;
		auto Time = GetTickCount64();

		if (std::abs(Fortnite_Version - 26.30) > 0.001 || Time < NextCheck)
			return;

		NextCheck = Time + 25;
		auto Pawn = GetLocalPawn();
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int SourceOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "SourceObject", false);

		if (!Pawn || !FortPawnClass || !Pawn->IsA(FortPawnClass) || ActiveCountOffset == -1 || (!IsEmoteRunning && Pawn->Get<int>(0xeb0) <= 0))
		{
			IsEmoteRunning = false;
			return;
		}

		void* Spec = nullptr;

		for (auto& Info : GetAbilities())
		{
			if (Info.Name.find("GAB_Emote") != std::string::npos && *((uint8*)Info.Spec + ActiveCountOffset) > 0)
				Spec = Info.Spec;
		}

		bool bWasRunning = IsEmoteRunning;
		IsEmoteRunning = Spec != nullptr;

		if (IsEmoteRunning && !bWasRunning)
		{
			Started = Time;
			LastState.clear();
			++Watched;
		}

		if (Watched > 15 || (!IsEmoteRunning && !bWasRunning))
			return;

		if (!IsEmoteRunning)
		{
			LOG_INFO(LogInit, "[Emote] watch: over after {} ms.", Time - Started);
			return;
		}

		if (!bWasRunning)
		{
			auto Source = SourceOffset != -1 ? GetSpecSource(Spec, SourceOffset) : nullptr; // the game reads it there too
			LOG_INFO(LogInit, "[Emote] watch: started, the emote is {}.", Source ? Source->GetName() : "MISSING");
		}

		static auto MontageFn = FindObject<UFunction>(L"/Script/Engine.AnimInstance.GetCurrentActiveMontage");
		auto AnimInstance = EmoteJump26::GetAnimInstance(Pawn);
		UObject* Montage = nullptr;

		if (AnimInstance && MontageFn)
			AnimInstance->ProcessEvent(MontageFn, &Montage);

		std::string Keys;

		for (auto [Key, Name] : { std::pair{ (int)'W', "W" }, { (int)'A', "A" }, { (int)'S', "S" }, { (int)'D', "D" }, { VK_SHIFT, "Shift" }, { VK_SPACE, "Space" }, { VK_LBUTTON, "Mouse" } })
		{
			if (GetAsyncKeyState(Key) & 0x8000)
				Keys += std::string(Keys.empty() ? "" : "+") + Name;
		}

		auto State = std::format("animation {}, keys {}, movement mode {}, weapon {}", Montage ? Montage->GetName() : AnimInstance ? "NONE" : "unknown (no anim instance)",
			Keys.empty() ? "none" : Keys, GetMovementMode(Pawn), GetObjectProp(Pawn, "CurrentWeapon") ? GetObjectProp(Pawn, "CurrentWeapon")->GetName() : "none");

		if (State != LastState)
		{
			LastState = State;
			LOG_INFO(LogInit, "[Emote] watch: {} ms: {}.", Time - Started, State);
		}
	}

	// Every script event of the emote's ability, with the exe code that ended it. Called for each ProcessEvent.
	inline void WatchEmoteEvents(UObject* Object, UFunction* Function)
	{
		static DWORD Thread = GetCurrentThreadId();
		static std::unordered_map<void*, bool> IsEmote;
		static int Logged = 0;

		if (!Object || !Function || Logged >= 150 || GetCurrentThreadId() != Thread || std::abs(Fortnite_Version - 26.30) > 0.001)
			return;

		auto Class = (UObject*)Object->ClassPrivate;
		auto Found = IsEmote.find(Class);

		if (Found == IsEmote.end())
			Found = IsEmote.emplace(Class, Class && Class->GetName().find("GAB_Emote") != std::string::npos).first;

		if (!Found->second)
			return;

		auto Name = Function->GetName();

		if (Name.find("CanActivate") != std::string::npos)
			return;

		++Logged;
		std::string Callers;

		if (Name.find("End") != std::string::npos || Name.find("Cancel") != std::string::npos || Name.find("Complete") != std::string::npos)
		{
			void* Frames[20]{};
			int Count = CaptureStackBackTrace(1, 20, Frames, nullptr);

			for (int i = 0; i < Count; ++i)
			{
				auto Offset = __int64(Frames[i]) - __int64(GetModuleHandleW(0));

				if (Offset > 0 && Offset < 0x20000000)
					Callers += std::format(" {:x}", Offset);
			}
		}

		LOG_INFO(LogInit, "[Emote] event {}{}{}.", Name, Callers.empty() ? "" : ", called from", Callers);
	}

	// A jump that never left the ground still counts, and then every other jump is refused. Forget it after a while.
	inline void TickStuckJump()
	{
		static ULONGLONG Since = 0, NextCheck = 0;
		auto Time = GetTickCount64();

		if (std::abs(Fortnite_Version - 26.30) > 0.001 || Time < NextCheck)
			return;

		NextCheck = Time + 50;

		auto Pawn = GetLocalPawn();
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		int CountOffset = Pawn && FortPawnClass && Pawn->IsA(FortPawnClass) ? Pawn->GetOffset("JumpCurrentCount", false) : -1;

		if (CountOffset == -1 || Pawn->Get<int>(CountOffset) <= 0 || GetMovementMode(Pawn) != 1 /* walking */)
		{
			Since = 0;
			return;
		}

		if (!Since)
			Since = Time;

		if (Time - Since < 500)
			return;

		Since = 0;

		if (IsEmoteRunning) // This would stop the emote's animation.
			return;

		EmoteJump26::Reset(Pawn, "on the ground with a jump still counted");
	}

	// Which keys the game has tied to actions right now, and whether the pawn has its input component. For comparing matches
	// where Space reaches the game with matches where it doesn't.
	inline void LogInput(UObject* Pawn, const char* When)
	{
		auto PC = GetLocalPC();
		auto Input = GetObjectProp(PC, "PlayerInput");
		auto PawnInput = GetObjectProp(Pawn, "InputComponent"), ControllerInput = GetObjectProp(PC, "InputComponent");
		int MappingsOffset = Input ? Input->GetOffset("EnhancedActionMappings", false) : -1;
		int ContextsOffset = Input ? Input->GetOffset("AppliedInputContexts", false) : -1;
		static auto MappingStruct = FindObject<UStruct>(L"/Script/EnhancedInput.EnhancedActionKeyMapping");
		static int ActionOffset = FindOffsetStruct("/Script/EnhancedInput.EnhancedActionKeyMapping", "Action", false);

		LOG_INFO(LogInit, "[Input] {}: pawn {}, its input component {}, the controller's {}, player input {}, {} mapping contexts.", When, Pawn ? Pawn->GetName() : "none",
			PawnInput ? PawnInput->GetName() : "NONE", ControllerInput ? ControllerInput->GetName() : "NONE", Input ? Input->GetName() : "NONE",
			ContextsOffset != -1 ? Input->Get<TArray<uint8>>(ContextsOffset).Num() : -1);

		if (MappingsOffset == -1 || !MappingStruct || ActionOffset == -1)
			return;

		auto& Mappings = Input->Get<TArray<uint8>>(MappingsOffset);
		int Size = MappingStruct->GetPropertiesSize();
		std::string Actions, Last;

		for (int i = 0; i < Mappings.Num() && i < 500; ++i)
		{
			auto Action = *(UObject**)((uint8*)Mappings.Data + (size_t)i * Size + ActionOffset);
			auto Name = Action ? Action->GetName() : std::string("null");

			if (Name != Last)
				Actions += (Actions.empty() ? "" : ", ") + Name;

			Last = Name;
		}

		LOG_INFO(LogInit, "[Input] {} key mappings: {}.", Mappings.Num(), Actions.empty() ? "none" : Actions);
	}

	// 22.40 and up: in some matches Space does nothing on the ground: the game's jump ability refuses before it asks the server,
	// while the character itself could jump. When a press starts nothing, log why, then make the character jump directly
	// (the server checks that jump like any other movement).
	inline void TickJump()
	{
		static bool bSpaceWasDown = false, bJumping = false;
		static ULONGLONG CheckAt = 0;
		static UObject* PressPawn = nullptr;
		static int Logged = 0;

		if (!HasServerFixes()) // 25.30 has it too (02:49 run, 27 December)
			return;

		static bool b2630 = std::abs(Fortnite_Version - 26.30) < 0.001; // the only one whose numbers below are known
		DWORD ForegroundProcess = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &ForegroundProcess);
		bool bSpace = ForegroundProcess == GetCurrentProcessId() && (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
		bool bPressed = bSpace && !bSpaceWasDown;
		bool bReleased = !bSpace && bSpaceWasDown;
		bSpaceWasDown = bSpace;

		if (!bPressed && !bReleased && !CheckAt)
			return;

		auto Pawn = GetLocalPawn();

		if (bReleased && bJumping)
		{
			bJumping = false;

			if (Pawn && Pawn == PressPawn)
				Params("/Script/Engine.Character.StopJumping").Call(Pawn);
		}

		auto CanJump = [](UObject* Character) {
			static auto CharacterClass = FindObject<UClass>(L"/Script/Engine.Character");
			Params P("/Script/Engine.Character.CanJump");
			return Character && CharacterClass && Character->IsA(CharacterClass) && GetMovementMode(Character) == 1 && P.Call(Character) && P.Get<bool>("ReturnValue", false);
		};

		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");
		static int LoggedRefusals = 0;

		if (b2630 && bPressed && Pawn && FortPawnClass && Pawn->IsA(FortPawnClass) && GetMovementMode(Pawn) == 1 && !CanJump(Pawn) && LoggedRefusals++ < 20)
		{
			LOG_INFO(LogInit, "[Jump] the character can't jump: emotes {}, last emote {}, flags 0x{:x}, jump count {} of {}.", Pawn->Get<int>(0xeb0),
				Pawn->Get<UObject*>(0xec0) ? "set" : "none", Pawn->Get<uint32>(0x45c), Pawn->Get<int>(0x474), Pawn->Get<int>(0x470));
		}

		// Per pawn: how often the game's own jump worked and failed, and whether we already tried to set its input up again.
		static UObject* InputPawn = nullptr;
		static int Worked = 0, Missed = 0;
		static bool bKeyBroken = false, bRestarted = false;

		if (bPressed && Pawn && Pawn != InputPawn)
		{
			InputPawn = Pawn;
			Worked = Missed = 0;
			bRestarted = false; // bKeyBroken stays: it has always been the whole match, and one working jump clears it.
		}

		// The game stands up before it jumps; our jump has to do that itself.
		if (bPressed && bKeyBroken && Pawn && FortPawnClass && Pawn->IsA(FortPawnClass) && GetMovementMode(Pawn) == 1 && ReadBit(Pawn, "bIsCrouched"))
		{
			Params("/Script/Engine.Character.UnCrouch").Call(Pawn);
			LOG_INFO(LogInit, "[Jump] Space while crouched and the key isn't reaching the game: standing up.");
			return;
		}

		if (bPressed && CanJump(Pawn))
		{
			// Not while a menu, the map or the chat has the cursor.
			auto PC = GetLocalPC();
			int CursorOffset = PC ? PC->GetOffset("bShowMouseCursor", false) : -1;

			if (CursorOffset != -1 && PC->ReadBitfieldValue(CursorOffset, GetFieldMask(PC->GetProperty("bShowMouseCursor", false))))
				return;

			// The game's own jump starts within a frame or two. Once it is known not to, don't make the player wait.
			CheckAt = GetTickCount64() + (bKeyBroken ? 1 : 100);
			PressPawn = Pawn;
			return;
		}

		if (!CheckAt || GetTickCount64() < CheckAt)
			return;

		CheckAt = 0;

		if (Pawn != PressPawn || !CanJump(Pawn)) // Already in the air (or mantling, or gone): the game's jump worked.
		{
			if (Pawn && Pawn == PressPawn && GetMovementMode(Pawn) == 3 /* falling */)
			{
				if (Worked++ == 0)
					LogInput(Pawn, "the game's own jump worked");

				if (bKeyBroken)
					LOG_INFO(LogInit, "[Jump] the game's own jump works again.");

				bKeyBroken = false;
			}

			return;
		}

		bKeyBroken = true;

		if (Missed++ == 0)
			LogInput(Pawn, "the game's own jump didn't start");

		static int ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);
		static int InputIDOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "InputID", false);
		static int AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability", false);
		SpecInfo Jump;

		for (auto& Info : GetAbilities())
		{
			if (Info.Name.find("Ability_Jump") == std::string::npos)
				continue;

			int Active = ActiveCountOffset != -1 ? (int)*((uint8*)Info.Spec + ActiveCountOffset) : -1;

			if (Logged < 10)
				LOG_INFO(LogInit, "[Jump] Space did nothing; {} (handle {}): active count {}, input {}.", Info.Name, Info.Handle, Active,
					InputIDOffset != -1 ? *(int*)((uint8*)Info.Spec + InputIDOffset) : -99);

			if (!Jump.Spec)
				Jump = Info;
		}

		if (Logged < 10)
		{
			auto Ability = Jump.Spec && AbilityOffset != -1 ? *(UObject**)((uint8*)Jump.Spec + AbilityOffset) : nullptr;
			LOG_INFO(LogInit, "[Jump] {}; blocked by: {}; needs: {}.", Ability ? "ability found" : "NO jump ability on the client",
				DescribeTags(Ability, "ActivationBlockedTags"), DescribeTags(Ability, "ActivationRequiredTags"));

			std::string Active;

			for (auto& Info : GetAbilities())
			{
				if (ActiveCountOffset != -1 && *((uint8*)Info.Spec + ActiveCountOffset) > 0)
					Active += (Active.empty() ? "" : ", ") + Info.Name;
			}

			LOG_INFO(LogInit, "[Jump] active abilities: {}.", Active.empty() ? "none" : Active);
		}

		// With this on, the game's own log (LogAbilitySystem) names the check that refuses the ability.
		if (Logged < 10)
		{
			auto ASC = GetASC(); // +0x390 (26.30): nonzero while the game holds back all abilities.
			LOG_INFO(LogInit, "[Jump] abilities held back: {}.", ASC && b2630 ? (int)ASC->Get<uint8>(0x390) : -1);
			Command(L"log LogAbilitySystem VeryVerbose");
		}

		bool bActivated = TryActivate(Jump);

		if (Logged < 10)
			Command(L"log LogAbilitySystem Verbose");

		if (!bActivated)
			Params("/Script/Engine.Character.Jump").Call(Pawn);

		bJumping = bSpace;

		if (!bSpace) // A quick tap: let go again next time round, after the jump has started.
			bJumping = bSpaceWasDown = true;

		if (Logged++ < 10)
			LOG_INFO(LogInit, "[Jump] {}.", bActivated ? "starting the ability directly worked, so the key isn't reaching it" : "the ability refused, so the character jumps without it");

		// Possibly the pawn's input was never set up. ClientRestart is what the server sends to make a client do that; ask
		// for it once per pawn, when the key has failed twice.
		if (bActivated && Missed == 2 && Worked == 0 && !bRestarted)
		{
			bRestarted = true;
			Params Restart("/Script/Engine.PlayerController.ClientRestart");
			bool bCalled = Restart.Set("NewPawn", Pawn).Call(GetLocalPC());
			LogInput(Pawn, bCalled ? "after setting the pawn's input up again" : "ClientRestart not found");
		}
	}

	// Space while sliding or swimming. The game's own key handling refuses there, so start the jump ourselves (hop26.h makes
	// the character allow it) and log what became of it.
	inline void TickHop()
	{
		static bool bSpaceWasDown = false;
		static ULONGLONG HopAt = 0, StopAt = 0, ReportAt = 0;
		static UObject* HopPawn = nullptr;
		static int HopMode = -1, Logged = 0;

		static ULONGLONG ForceAt = 0; // builds where only we can finish the jump

		if (!RvaOnBuild(26.30, 1) && !RvaOnBuild(25.30, 1) && !RvaOnBuild(27.11, 1) && !RvaOnBuild(28.00, 1) && !RvaOnBuild(30.00, 1))
			return;

		Hop26::TickLeap();

		DWORD ForegroundProcess = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &ForegroundProcess);
		bool bSpace = ForegroundProcess == GetCurrentProcessId() && (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
		bool bPressed = bSpace && !bSpaceWasDown;
		bSpaceWasDown = bSpace;

		if (!bPressed && !HopAt && !StopAt && !ReportAt && !ForceAt)
			return;

		auto Time = GetTickCount64();
		auto Pawn = GetLocalPawn();
		static auto FortPawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (!Pawn || !FortPawnClass || !Pawn->IsA(FortPawnClass) || (!bPressed && Pawn != HopPawn))
		{
			HopAt = StopAt = ReportAt = ForceAt = 0;
			return;
		}

		auto Describe = [&] {
			auto UpwardSpeed = Hop26::GetMovement(Pawn) ? Hop26::GetUpwardSpeed(Hop26::GetMovement(Pawn)) : nullptr;
			return std::format("movement mode {} custom {}, going up at {:.0f}, crouched {}", (int)GetMovementMode(Pawn), Hop26::ReadCustomMode(Pawn),
				UpwardSpeed ? *UpwardSpeed : 0.0, ReadBit(Pawn, "bIsCrouched"));
		};

		if (bPressed && Hop26::ReadCustomMode(Pawn) != -1)
		{
			if (Logged++ < 60)
				LOG_INFO(LogInit, "[Hop] Space: {}.", Describe());

			if (Hop26::IsInHopMode(Pawn))
			{
				HopPawn = Pawn;
				HopMode = Hop26::ReadCustomMode(Pawn);
				HopAt = Time + 50; // The game's own jump goes first.
			}
		}

		if (HopAt && Time >= HopAt)
		{
			HopAt = 0;
			ReportAt = Time + 250;

			if (Hop26::ReadCustomMode(Pawn) == HopMode)
			{
				Params("/Script/Engine.Character.Jump").Call(Pawn);
				// The leap out of the water gets faster for as long as the jump is held, from 600 to 900 in 12 frames. Let go too
				// early, and the player falls back in (13:36 on 25 December).
				static int Swimming = Hop26::GetCustomMode("::SurfaceSwimming");
				StopAt = Time + (HopMode == Swimming ? 350 : 100);

				if (!Hop26::HasDoJump())
					ForceAt = Time + 50;
			}
		}

		if (ForceAt && Time >= ForceAt)
		{
			ForceAt = 0;

			if (Hop26::ReadCustomMode(Pawn) == HopMode)
				Hop26::HopOurselves(Pawn, HopMode);
		}

		if (StopAt && Time >= StopAt)
		{
			StopAt = 0;
			Params("/Script/Engine.Character.StopJumping").Call(Pawn);
		}

		if (ReportAt && Time >= ReportAt)
		{
			ReportAt = 0;

			if (Logged < 60)
				LOG_INFO(LogInit, "[Hop] afterwards: {}.", Describe());
		}
	}

	inline std::vector<Step> Steps;
	inline int StepIndex = -1;
	inline ULONGLONG StepDue = 0;
	inline bool bStarted = false;
	inline int Passed = 0, Failed = 0, Skipped = 0;
	inline std::string FailedNames;

	// Scratch values shared between a step's Start and Check.
	inline double StartZ = 0;
	inline uint8 SeenMode = 0;
	inline UObject* DoorActor = nullptr;
	inline bool bDoorWasOpen = false;
	inline int DoorOffset = -1;
	inline uint8 DoorMask = 0;

	inline Step* Current() { return StepIndex >= 0 && StepIndex < (int)Steps.size() ? &Steps[StepIndex] : nullptr; }

	inline void Detail(const std::string& Text)
	{
		if (auto S = Current())
			S->Detail = Text;
	}

	inline std::vector<Step> BuildSteps()
	{
		std::vector<Step> S;

		S.push_back({ "info", 0.f, [] {
			auto Pawn = GetLocalPawn();
			auto Abilities = GetAbilities();
			std::string Names;

			for (auto& A : Abilities)
				Names += (Names.empty() ? "" : ", ") + A.Name;

			auto Loc = GetLocation(Pawn);
			LOG_INFO(LogInit, "[SelfTest] pawn {} at ({:.0f}, {:.0f}, {:.0f}), movement mode {}, {} abilities: {}", Pawn ? Pawn->GetName() : "none",
				Loc.X, Loc.Y, Loc.Z, GetMovementMode(Pawn), Abilities.size(), Names);

			// Client-side inventory, to see what the quickbar can use.
			auto PC = GetLocalPC();
			auto Inventory = GetObjectProp(PC, "WorldInventory");
			int InventoryOffset = Inventory ? Inventory->GetOffset("Inventory", false) : -1;
			static int EntriesOffset = FindOffsetStruct("/Script/FortniteGame.FortItemList", "ReplicatedEntries", false);
			static auto EntryStruct = FindObject<UStruct>(L"/Script/FortniteGame.FortItemEntry");
			static int DefOffset = FindOffsetStruct("/Script/FortniteGame.FortItemEntry", "ItemDefinition", false);

			if (InventoryOffset != -1 && EntriesOffset != -1 && EntryStruct && DefOffset != -1)
			{
				auto& Entries = *(TArray<uint8>*)(__int64(Inventory) + InventoryOffset + EntriesOffset);
				int Size = EntryStruct->GetPropertiesSize();
				std::string Items;

				for (int i = 0; i < Entries.Num(); ++i)
				{
					auto Def = *(UObject**)((uint8*)Entries.Data + (size_t)i * Size + DefOffset);
					Items += (Items.empty() ? "" : ", ") + (Def ? Def->GetName() : std::string("null"));
				}

				LOG_INFO(LogInit, "[SelfTest] client inventory ({}): {}", Entries.Num(), Items);
			}
			else
				LOG_INFO(LogInit, "[SelfTest] client inventory not readable (WorldInventory {}).", __int64(Inventory));
		}, [] { return GetLocalPawn() ? 1 : 0; } });

		auto JumpStep = [](const std::string& Name) {
			return Step{ Name, 0.3f, [] {
				auto Pawn = GetLocalPawn();
				StartZ = GetLocation(Pawn).Z;
				Params("/Script/Engine.Character.Jump").Call(Pawn);
			}, [] {
				auto Pawn = GetLocalPawn();
				Params("/Script/Engine.Character.StopJumping").Call(Pawn);
				double Rise = GetLocation(Pawn).Z - StartZ;
				auto Mode = GetMovementMode(Pawn);
				Detail(std::format("rose {:.0f} units, movement mode {}", Rise, Mode));
				return Rise > 20 || Mode == 3 /* falling */ ? 1 : 0;
			} };
		};

		S.push_back(JumpStep("jump"));

		S.push_back({ "sprint", 1.0f, [] {
			auto Sprint = FindAbility("TacticalSprint");

			if (!Sprint.Spec)
				Sprint = FindAbility("Sprint");

			Detail(Sprint.Spec ? std::format("{}: TryActivateAbility {}", Sprint.Name, TryActivate(Sprint)) : "no sprint ability on the client");
		}, [] { return Current()->Detail.find("true") != std::string::npos ? 1 : 0; } });

		// Slide is not activated directly: it needs input event data, and a bare activation left it stuck on the server.
		S.push_back({ "slide", 0.f, [] {
			auto Slide = FindAbility("Slide");
			Detail(Slide.Spec ? Slide.Name + " is granted (try sliding by hand)" : "no slide ability on the client");
		}, [] { return Current()->Detail.find("granted") != std::string::npos ? 1 : 0; } });

		S.push_back(JumpStep("jump-after-slide"));

		S.push_back({ "emote", 1.0f, [] {
			auto Emote = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/Dances/EID_DanceMoves.EID_DanceMoves");

			Params P("/Script/FortniteGame.FortPlayerController.ServerPlayEmoteItem");
			bool bSent = Emote && P.Set("EmoteAsset", Emote).Call(GetLocalPC());
			Detail(std::format("emote asset {}, RPC sent {} (check reboot.log for the server side)", Emote ? "found" : "missing", bSent));
		}, [] { return Current()->Detail.find("sent true") != std::string::npos ? 1 : 0; } });

		S.push_back({ "door", 1.5f, [] {
			DoorActor = nullptr;
			auto Pawn = GetLocalPawn();
			auto Loc = GetLocation(Pawn);
			static auto BuildingSMActorClass = FindObject<UClass>(L"/Script/FortniteGame.BuildingSMActor");
			auto Actors = UGameplayStatics::GetAllActorsOfClass(GetWorld(), BuildingSMActorClass);
			double Best = 1500;

			for (int i = 0; i < Actors.Num(); ++i)
			{
				auto Actor = Actors.at(i);
				auto L = GetLocation(Actor);
				double D = std::sqrt((L.X - Loc.X) * (L.X - Loc.X) + (L.Y - Loc.Y) * (L.Y - Loc.Y) + (L.Z - Loc.Z) * (L.Z - Loc.Z));

				if (D < Best && Actor->GetOffset("bDoorOpen", false) != -1)
				{
					Best = D;
					DoorActor = Actor;
				}
			}

			Actors.Free();

			if (!DoorActor)
			{
				Detail("no door within 15 m");
				return;
			}

			DoorOffset = DoorActor->GetOffset("bDoorOpen", false);
			DoorMask = GetFieldMask(DoorActor->GetProperty("bDoorOpen", false));
			bDoorWasOpen = DoorActor->ReadBitfieldValue(DoorOffset, DoorMask);

			static auto InteractionClass = FindObject<UClass>(L"/Script/FortniteGame.FortControllerComponent_Interaction");
			auto Interaction = InteractionClass ? ((AActor*)GetLocalPC())->GetComponentByClass(InteractionClass) : nullptr;
			bool bSent = Interaction && Params("/Script/FortniteGame.FortControllerComponent_Interaction.ServerAttemptInteract")
				.Set("ReceivingActor", (UObject*)DoorActor).Call(Interaction);

			Detail(std::format("{} at {:.0f} units, was {}, RPC sent {}", DoorActor->GetName(), Best, bDoorWasOpen ? "open" : "closed", bSent));
		}, [] {
			if (!DoorActor)
				return -1;

			bool bNow = DoorActor->ReadBitfieldValue(DoorOffset, DoorMask);
			Current()->Detail += std::format(", now {} on the client", bNow ? "open" : "closed");
			return bNow != bDoorWasOpen ? 1 : 0;
		} });

		S.push_back({ "players-left", 0.f, [] {
			auto GameState = GetObjectProp((UObject*)GetWorld(), "GameState");
			int PlayersLeftOffset = GameState ? GameState->GetOffset("PlayersLeft", false) : -1;
			int BotsLeftOffset = GameState ? GameState->GetOffset("PlayerBotsLeft", false) : -1;
			int PlayersLeft = PlayersLeftOffset == -1 ? -1 : GameState->Get<int>(PlayersLeftOffset), BotsLeft = BotsLeftOffset == -1 ? -1 : GameState->Get<int>(BotsLeftOffset);

			// Bots are in one or the other, depending on the build.
			Detail(std::format("PlayersLeft {}, PlayerBotsLeft {}, total {},", PlayersLeft, BotsLeft, (std::max)(0, PlayersLeft) + (std::max)(0, BotsLeft)));
		}, [] { return Current()->Detail.find("total 1,") == std::string::npos && Current()->Detail.find("total 0,") == std::string::npos ? 1 : 0; } });

		return S;
	}

	inline void Begin()
	{
		Steps = BuildSteps();
		StepIndex = -1;
		Passed = Failed = Skipped = 0;
		FailedNames.clear();
		bStarted = true;
		StepDue = 0;
		LOG_INFO(LogInit, "[SelfTest] starting ({} steps).", Steps.size());
	}

	// Called from the game thread (console.dll's ProcessEvent hook) about every 100 ms.
	inline void Tick()
	{
		if (!bStarted || GetTickCount64() < StepDue)
			return;

		if (auto S = Current())
		{
			int Result = S->Check ? S->Check() : 1;
			(Result > 0 ? Passed : Result == 0 ? Failed : Skipped)++;

			if (Result == 0)
				FailedNames += (FailedNames.empty() ? "" : ", ") + S->Name;

			LOG_INFO(LogInit, "[SelfTest] {} {}{}{}", Result > 0 ? "PASS" : Result == 0 ? "FAIL" : "SKIP", S->Name, S->Detail.empty() ? "" : ": ", S->Detail);
		}

		StepIndex++;

		if (StepIndex >= (int)Steps.size())
		{
			bStarted = false;
			LOG_INFO(LogInit, "[SelfTest] SELFTEST {}/{} passed{}{}", Passed, Passed + Failed, Skipped ? std::format(" ({} skipped)", Skipped) : "",
				FailedNames.empty() ? "" : ": FAIL " + FailedNames);
			return;
		}

		auto S = Current();

		if (!GetLocalPawn() && S->Name != "info")
		{
			S->Detail = "no pawn";
			StepDue = 0;
			return;
		}

		if (S->Start)
			S->Start();

		StepDue = GetTickCount64() + (ULONGLONG)(S->Delay * 1000);
	}

	// ---- Command file -------------------------------------------------------------------------------------------

	inline std::filesystem::path CommandFile()
	{
		wchar_t Temp[MAX_PATH] = {};
		GetTempPathW(MAX_PATH, Temp);
		return std::filesystem::path(Temp) / L"FishMP" / L"cmd.txt";
	}

	// Returns lines to run; "selftest" and "dev on"/"dev off" are handled by the caller like typed commands.
	inline std::vector<std::wstring> PollCommandFile()
	{
		std::vector<std::wstring> Lines;
		std::error_code Error;
		auto Path = CommandFile();

		if (!std::filesystem::exists(Path, Error))
			return Lines;

		{
			std::wifstream File(Path);
			std::wstring Line;

			while (std::getline(File, Line))
			{
				while (!Line.empty() && (Line.back() == L'\r' || iswspace(Line.back()))) Line.pop_back();

				if (!Line.empty())
					Lines.push_back(Line);
			}
		}

		std::filesystem::remove(Path, Error);
		return Lines;
	}
}
