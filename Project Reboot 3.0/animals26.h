#pragma once

// 26.x: animals. The living world manager should spawn them, but its TrySpawnEvent is an empty shell in this exe. So have the
// game's AI spawner make this season's animals near the players. (-noanimals turns them off.)

#include "reboot.h"
#include "ai26.h"
#include "bytecodedump26.h"
#include "DataTable.h"
#include "fishbots.h"
#include "livingworld26.h"
#include "vehicles26.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Animals26
{
	constexpr double VolumeDistance = 15000.0, ClosestToPlayer = 2500.0, RemoveDistance = 30000.0; // cm
	constexpr size_t MostAtOnce = 10;
	constexpr int MostPerMatch = 80;

	struct FKind
	{
		std::string Name;
		UClass* Class = nullptr; // the spawner data's blueprint
		int Requests = 0, Made = 0;
	};

	struct FAnimal
	{
		AActor* Actor;
		int Index, Serial;
		std::string Kind;
		FVector LastAt{};
		ULONGLONG StillSince = 0, NextWalk = 0;
		bool bOurs = false; // its own brain doesn't move it, so we do
		int Walks = 0;
		ULONGLONG SentAt = 0; // on its last walk, until that is checked
		FVector SentFrom{}, Goal{};
		int Stuck = 0;
		float RunSpeed = 0.f; // its own top speed; it only runs from danger
		ULONGLONG ScaredUntil = 0; // runs from players further away too
	};

	inline std::vector<FKind> Kinds;
	inline bool bFailed = false;

	inline bool Read(const void* From, void* To, size_t Size)
	{
		__try
		{
			memcpy(To, From, Size);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline bool Has(const std::string& Text, std::initializer_list<const char*> Parts)
	{
		return std::any_of(Parts.begin(), Parts.end(), [&](const char* Part) { return Text.find(Part) != std::string::npos; });
	}

	inline bool IsSpawnerData(UStruct* Class)
	{
		static UStruct* Bases[] = { FishBots::NativeAI::FindScriptClass("FortAthenaAISpawnerData"), FishBots::NativeAI::FindScriptClass("FortAthenaAIBotSpawnerData") };

		for (; Class; Class = Class->GetSuperStruct())
		{
			if (Class == Bases[0] && Bases[0] || Class == Bases[1] && Bases[1])
				return true;
		}

		return false;
	}

	// Goes through the memory of a table row and finds every asset it names: soft references hold the package's and the asset's
	// name (4 bytes each in this exe), others are plain pointers.
	struct FReader
	{
		std::unordered_map<uint64, UObject*> Objects;
		std::unordered_map<uint32, std::string> Names;
		std::unordered_map<uint64, int> Visited; // address > how deep the look went there, for one asset or row
		int Left = 12000000; // values, so that this always ends

		const std::string& GetName(uint32 Value)
		{
			auto [Found, bNew] = Names.try_emplace(Value);

			if (bNew && (Value >> 16) < 2048)
			{
				FName Name{};
				Name.ComparisonIndex.Value = Value;
				BytecodeDump26::TryNameToString(&Name, &Found->second);
			}

			return Found->second;
		}

		void Scan(const void* From, size_t Size, int Depth, std::set<std::string>& Out)
		{
			Visited.clear();
			ScanDeeper(From, Size, Depth, Out);
		}

		void ScanDeeper(const void* From, size_t Size, int Depth, std::set<std::string>& Out)
		{
			std::vector<uint32> Values(Size / 4);

			if (Values.empty() || !Read(From, Values.data(), Values.size() * 4))
				return;

			for (size_t i = 0; i + 1 < Values.size() && Left > 0; ++i, --Left)
			{
				if (Values[i] && Values[i + 1])
				{
					auto Package = GetName(Values[i]);

					if (Package.size() > 5 && Package[0] == '/' && Package.find(' ') == std::string::npos)
					{
						if (auto Asset = GetName(Values[i + 1]); !Asset.empty() && Asset[0] != '/')
							Out.insert(Package + "." + Asset);

						continue;
					}
				}

				if (i % 2 || i + 3 >= Values.size())
					continue;

				uint64 Pointer = Values[i] | (uint64)Values[i + 1] << 32;

				if (Pointer < 0x10000 || Pointer > 0x7FFFFFFFFFFF)
					continue;

				if (auto Object = Objects.find(Pointer); Object != Objects.end())
				{
					auto Path = Object->second->GetPathName();

					if (Path.size() > 1 && Path[0] == '/' && !Path.starts_with("/Script/"))
						Out.insert(Path);

					continue;
				}

				int Count = (int)Values[i + 2], Max = (int)Values[i + 3];

				if (Depth <= 0 || Count <= 0 || Count > 64 || Max < Count || Max > 128)
					continue;

				if (auto [Before, bNew] = Visited.try_emplace(Pointer, Depth); bNew || Before->second < Depth)
				{
					Before->second = Depth;
					ScanDeeper((void*)Pointer, (std::min)(Count * 0x100, 0x1000), Depth - 1, Out);
				}
			}
		}
	};

	// This season's animals. They used to be read from the living world's tables, which loaded hundreds of the assets named there,
	// and in every build that did so (d43104c to 1bd0d9f) swings of the pickaxe hit nothing and emotes didn't start.
	inline void LoadKinds()
	{
		auto Started = GetTickCount64();
		static auto BlueprintClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
		std::string Names;

		for (std::string Path : { "/Irwin/AI/AISpawnerData/Nug/BP_AISpawnerData_Irwin_Nug", "/Irwin/AI/AISpawnerData/Nug/BP_AISpawnerData_Irwin_Nug_Loot",
			"/Irwin/AI/AISpawnerData/Nug/BP_AISpawnerData_Irwin_Nug_Var01", "/Irwin/AI/AISpawnerData/Nug/BP_AISpawnerData_Irwin_Nug_Var02",
			"/Irwin/AI/AISpawnerData/Robert/BP_AISpawnerData_Irwin_Robert", "/Irwin/AI/AISpawnerData/Smackie/BP_AISpawnerData_Irwin_Smackie",
			"/Labrador/AISpawnerData/BP_AISpawnerData_Labrador" })
		{
			auto Name = Path.substr(Path.rfind('/') + 1) + "_C";
			auto Class = LoadObject<UClass>(Path + "." + Name, BlueprintClass);
			Names += " " + Name + (Class ? "" : " (can't load)");

			if (Class && IsSpawnerData(Class))
			{
				Class->AddToRoot();
				Kinds.push_back({ Name, Class });
			}
		}

		LOG_INFO(LogDev, "Animals: loaded{} in {} ms.", Names, GetTickCount64() - Started);
	}

	// The ground below a place, if it's the open landscape (not a roof, a tree or the sea).
	inline bool FindGround(AActor* Anyone, FVector& At)
	{
		static FishBots::FnCall Call("/Script/Engine.KismetSystemLibrary.LineTraceSingleByProfile");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		static int ComponentOffset = FindOffsetStruct("/Script/Engine.HitResult", "Component", false);
		static int NormalOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactNormal", false);
		static int PointOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactPoint", false);
		static FName Profile = UKismetStringLibrary::Conv_StringToName(L"Pawn");
		int HitOffset = Call.Offset("OutHit");

		if (!Call.IsValid() || !Library || HitOffset == -1 || ComponentOffset <= 0 || NormalOffset <= 0 || PointOffset <= 0)
			return false;

		Call.Reset().Set<UObject*>("WorldContextObject", Anyone).Set("Start", At + FVector{ 0, 0, 6000 }).Set("End", At - FVector{ 0, 0, 8000 })
			.Set("ProfileName", Profile).Set("bIgnoreSelf", true).Call(Library);

		if (!Call.Get<bool>("ReturnValue", false))
			return false;

		auto Hit = Call.Params.data() + HitOffset;
		auto Component = ((TWeakObjectPtr<UObject>*)(Hit + ComponentOffset))->Get();

		if (!Component || ((FVector*)(Hit + NormalOffset))->Z < 0.8 || Component->GetFullName().find("andscape") == std::string::npos)
			return false;

		At = *(FVector*)(Hit + PointOffset);
		return true;
	}

	// A place in one of the living world's areas near a player, or else just somewhere around them.
	inline bool FindPlace(const std::vector<FVector>& Players, AActor* Anyone, FVector& Result)
	{
		static auto VolumeClass = FindObject<UClass>(L"/Script/LagerRuntime.FortAthenaLivingWorldVolume");
		static FishBots::FnCall Bounds("/Script/Engine.Actor.GetActorBounds");
		auto& Player = Players[rand() % Players.size()];
		std::vector<std::pair<FVector, FVector>> Areas;

		if (VolumeClass && Bounds.IsValid())
		{
			auto Volumes = UGameplayStatics::GetAllActorsOfClass(GetWorld(), VolumeClass);

			for (int i = 0; i < Volumes.Num(); ++i)
			{
				if (!Volumes.at(i))
					continue;

				Bounds.Reset().Call(Volumes.at(i));
				auto Middle = Bounds.Get<FVector>("Origin");

				if (Vehicles26::Distance(Middle, Player) < VolumeDistance)
					Areas.push_back({ Middle, Bounds.Get<FVector>("BoxExtent") });
			}

			Volumes.Free();
		}

		for (int Try = 0; Try < 6; ++Try)
		{
			FVector At = Player;

			if (!Areas.empty() && Try < 4)
			{
				auto& [Middle, Extent] = Areas[rand() % Areas.size()];
				At = Middle;
				At.X += FishBots::RandomRange(-1.f, 1.f) * (std::min)((double)Extent.X, 5000.0);
				At.Y += FishBots::RandomRange(-1.f, 1.f) * (std::min)((double)Extent.Y, 5000.0);
			}
			else
			{
				float Angle = FishBots::RandomRange(0.f, 6.283f), Far = FishBots::RandomRange(4000.f, 9000.f);
				At.X += std::cos(Angle) * Far;
				At.Y += std::sin(Angle) * Far;
			}

			if (!FindGround(Anyone, At) || std::any_of(Players.begin(), Players.end(), [&](const FVector& Other) { return Vehicles26::Distance(Other, At) < ClosestToPlayer; }))
				continue;

			At.Z += 120;
			Result = At;
			return true;
		}

		return false;
	}

	inline bool Request(FKind& Kind, const FVector& At)
	{
		auto Base = FishBots::NativeAI::FindScriptClass("FortAthenaAISpawnerData");
		static FishBots::FnCall Create(FishBots::NativeAI::FindAIFnPath("FortAthenaAISpawnerData.CreateComponentListFromClass"));
		static FishBots::FnCall Spawn(FishBots::NativeAI::FindAIFnPath("AthenaAISpawner.RequestSpawn"));
		auto Spawner = FishBots::NativeAI::GetAISpawner();

		if (!Base || !Spawner || !Create.IsValid() || !Spawn.IsValid())
			return false;

		Create.Reset().Set<UObject*>("AISpawnerDataClass", Kind.Class).Set<UObject*>("OuterObject", GetWorld()).Call(Base->CreateDefaultObject());
		auto List = Create.Get<UObject*>("ReturnValue", nullptr);

		if (!List)
			return false;

		FTransform Transform{};
		Transform.Translation = At;
		Transform.Scale3D = FVector(1, 1, 1);
		FRotator Facing{};
		Facing.Yaw = FishBots::RandomRange(-180.f, 180.f);
		Transform.Rotation = Facing.Quaternion();
		Spawn.Reset().Set<UObject*>("AISpawnerComponentList", List).Set<FTransform>("SpawnTransform", Transform).Set<bool>("bUrgentRequest", true).Call(Spawner);
		return Spawn.Get<int>("ReturnValue", -1) >= 0;
	}

	// An animal that was sent for a walk and didn't go: write down what its body says, and put right what is clearly wrong.
	inline void CheckLegs(FAnimal& Animal)
	{
		static FishBots::FnCall Active("/Script/Engine.ActorComponent.IsActive"), Ticks("/Script/Engine.ActorComponent.IsComponentTickEnabled"),
			MaxSpeed("/Script/Engine.MovementComponent.GetMaxSpeed"), Activate("/Script/Engine.ActorComponent.Activate"),
			SetTicks("/Script/Engine.ActorComponent.SetComponentTickEnabled"), SetMode("/Script/Engine.CharacterMovementComponent.SetMovementMode");
		static FLogBudget Budget{ 40 };
		auto Pawn = (UObject*)Animal.Actor;
		int Offset = Pawn->GetOffset("CharacterMovement", false);
		auto Movement = Offset != -1 ? Pawn->Get<UObject*>(Offset) : nullptr;
		auto Read8 = [](UObject* Object, const char* Name) { int At = Object->GetOffset(Name, false); return At != -1 ? (int)Object->Get<uint8>(At) : -1; };

		if (!Movement)
		{
			if (Budget.Take())
				LOG_WARN(LogDev, "Animals: {} has no legs (CharacterMovement).", Pawn->GetName());

			return;
		}

		bool bActive = Active.Reset().Call(Movement) && Active.Get<bool>("ReturnValue", false), bTicks = Ticks.Reset().Call(Movement) && Ticks.Get<bool>("ReturnValue", false);
		float Speed = MaxSpeed.Reset().Call(Movement) ? MaxSpeed.Get<float>("ReturnValue", -1.f) : -1.f;
		int Mode = Read8(Movement, "MovementMode"), WalkOffset = Movement->GetOffset("MaxWalkSpeed", false), VelocityOffset = Movement->GetOffset("Velocity", false);
		auto Velocity = VelocityOffset != -1 ? Movement->Get<FVector>(VelocityOffset) : FVector{};
		std::string Changed;

		if (!bActive && Activate.Reset().Set("bReset", true).Call(Movement))
			Changed += " woken up";

		if (!bTicks && SetTicks.Reset().Set("bEnabled", true).Call(Movement))
			Changed += " ticking";

		if ((Mode == 0 || Mode == 6 && Speed < 100.f) && SetMode.Reset().Set("NewMovementMode", (uint8)1).Call(Movement))
			Changed += " walking";

		if (Speed >= 0.f && Speed < 10.f && WalkOffset != -1)
		{
			Movement->Get<float>(WalkOffset) = 350.f;
			Changed += " speed 350";
		}

		static FishBots::FnCall MoveStatus("/Script/AIModule.AIController.GetMoveStatus");
		auto Controller = ((APawn*)Pawn)->GetController();
		int Status = Controller && MoveStatus.Reset().Call((UObject*)Controller) ? (int)MoveStatus.Get<uint8>("ReturnValue", 255) : -1;
		int AccelerationOffset = Movement->GetOffset("Acceleration", false);
		auto Acceleration = AccelerationOffset != -1 ? Movement->Get<FVector>(AccelerationOffset) : FVector{};

		if (Budget.Take())
			LOG_INFO(LogDev, "Animals: {}: move status {} (3 is moving), acceleration {:.0f} {:.0f}, central {}.", Pawn->GetName(), Status, (double)Acceleration.X, (double)Acceleration.Y,
				Movement->Get<UObject*>(0xF80) != nullptr); // the game state, see KeepLegsOn

		if (Budget.Take())
			LOG_INFO(LogDev, "Animals: {} didn't go (try {}): {} active {}, ticks {}, mode {}, top speed {:.0f}, walk speed {:.0f}, velocity {:.0f} {:.0f} {:.0f}, roles {} {}. Changed:{}.", Pawn->GetName(), Animal.Stuck,
				((UObject*)Movement->ClassPrivate)->GetName(), bActive, bTicks, Mode, Speed, WalkOffset != -1 ? Movement->Get<float>(WalkOffset) : -1.f, (double)Velocity.X, (double)Velocity.Y, (double)Velocity.Z,
				Read8(Pawn, "Role"), Read8(Pawn, "RemoteRole"), Changed.empty() ? " nothing" : Changed);
	}

	// Path following sets an animal's speed at once and doesn't turn it, so it slid around like a toy. Speed up and slow down, look
	// where it goes, and stroll unless it runs away. Returns the speed.
	inline float SetGait(FAnimal& Animal, bool bRun)
	{
		static std::set<UObject*> Logged; // by class
		auto Pawn = (UObject*)Animal.Actor;
		int Offset = Pawn->GetOffset("CharacterMovement", false);
		auto Movement = Offset != -1 ? Pawn->Get<UObject*>(Offset) : nullptr;
		int SpeedOffset = Movement ? Movement->GetOffset("MaxWalkSpeed", false) : -1;

		if (SpeedOffset == -1)
			return 200.f;

		auto GetFlag = [](UObject* Object, const char* Name) {
			int At = Object->GetOffset(Name, false);
			return At != -1 ? (int)Object->ReadBitfieldValue(At, GetFieldMask(Object->GetProperty(Name, false))) : -1;
		};
		auto SetFlag = [](UObject* Object, const char* Name, bool bValue) {
			if (int At = Object->GetOffset(Name, false); At != -1)
				Object->SetBitfieldValue(At, GetFieldMask(Object->GetProperty(Name, false)), bValue);
		};

		auto& Speed = Movement->Get<float>(SpeedOffset);
		int RateOffset = Movement->GetOffset("RotationRate", false), BrakeOffset = Movement->GetOffset("MaxAcceleration", false), NetOffset = Pawn->GetOffset("NetUpdateFrequency", false);

		if (Animal.RunSpeed <= 0.f)
		{
			Animal.RunSpeed = (std::clamp)(Speed, 300.f, 900.f);

			if (Logged.insert((UObject*)Pawn->ClassPrivate).second && Logged.size() < 12)
				LOG_INFO(LogDev, "Animals: {} by itself: walk speed {:.0f}, turns to its way {}, turns to its controller {} / {}, turn rate {:.0f}, speeds up {} by {:.0f}, sent {:.0f} times a second.",
					Pawn->GetName(), Speed, GetFlag(Movement, "bOrientRotationToMovement"), GetFlag(Movement, "bUseControllerDesiredRotation"), GetFlag(Pawn, "bUseControllerRotationYaw"),
					RateOffset != -1 ? (double)Movement->Get<FRotator>(RateOffset).Yaw : -1.0, GetFlag(Movement, "bRequestedMoveUseAcceleration"),
					BrakeOffset != -1 ? Movement->Get<float>(BrakeOffset) : -1.f, NetOffset != -1 ? Pawn->Get<float>(NetOffset) : -1.f);

			SetFlag(Movement, "bOrientRotationToMovement", true);
			SetFlag(Movement, "bUseControllerDesiredRotation", false);
			SetFlag(Movement, "bRequestedMoveUseAcceleration", true);
			SetFlag(Pawn, "bUseControllerRotationYaw", false);

			if (BrakeOffset != -1)
				Movement->Get<float>(BrakeOffset) = 900.f;

			if (NetOffset != -1 && Pawn->Get<float>(NetOffset) < 20.f)
				Pawn->Get<float>(NetOffset) = 20.f;
		}

		if (RateOffset != -1)
			Movement->Get<FRotator>(RateOffset).Yaw = bRun ? 360.f : 150.f;

		Speed = bRun ? Animal.RunSpeed : (std::clamp)(Animal.RunSpeed * 0.28f, 130.f, 230.f);
		return Speed;
	}

	// An animal's own brain stands still on our server. One that hasn't moved for a while is sent for walks near where it is, and
	// away from a player who comes close.
	inline void Walk(FAnimal& Animal, const std::vector<FVector>& Players, ULONGLONG Time)
	{
		auto At = Animal.Actor->GetActorLocation();

		if (Vehicles26::Distance(At, Animal.LastAt) > 150)
		{
			Animal.LastAt = At;
			Animal.StillSince = Time;
		}

		if (!Animal.StillSince)
			Animal.StillSince = Time;

		auto Controller = (AController*)((APawn*)Animal.Actor)->GetController();

		if (!Controller || !Animal.bOurs && Time - Animal.StillSince < 12000)
			return;

		if (!Animal.bOurs)
		{
			Animal.bOurs = true;
			static FLogBudget Budget{ 12 };

			if (Budget.Take())
			{
				static FishBots::FnCall Running("/Script/AIModule.BrainComponent.IsRunning");
				static FishBots::FnCall Paused("/Script/AIModule.BrainComponent.IsPaused");
				int BrainOffset = Controller->GetOffset("BrainComponent", false);
				auto Brain = BrainOffset != -1 ? Controller->Get<UObject*>(BrainOffset) : nullptr;
				bool bRunning = Brain && Running.Reset().Call(Brain) && Running.Get<bool>("ReturnValue", false);
				bool bPaused = Brain && Paused.Reset().Call(Brain) && Paused.Get<bool>("ReturnValue", false);

				LOG_INFO(LogDev, "Animals: {} stands still, so we walk it. Controller {}, brain {} ({}), running {}, paused {}.", Animal.Actor->GetName(), Controller->GetName(),
					Brain ? Brain->GetName() : "none", Brain ? ((UObject*)Brain->ClassPrivate)->GetName() : "-", bRunning, bPaused);
			}
		}

		if (Animal.SentAt && Time - Animal.SentAt > 2500)
		{
			Animal.SentAt = 0;
			double Gone = Vehicles26::Distance(At, Animal.SentFrom);
			static FLogBudget Went{ 20 };

			if (Gone < 60 && ++Animal.Stuck <= 4)
				CheckLegs(Animal);
			else if (Gone >= 60 && Went.Take())
				LOG_INFO(LogDev, "Animals: {} went {:.0f} cm in 2.5 s.", Animal.Actor->GetName(), Gone);
		}

		const FVector* Closest = nullptr;

		for (auto& Player : Players)
		{
			if (Vehicles26::Distance(Player, At) < (Time < Animal.ScaredUntil ? 4000 : 1500) && (!Closest || Vehicles26::Distance(Player, At) < Vehicles26::Distance(*Closest, At)))
				Closest = &Player;
		}

		if (Time < Animal.NextWalk && !(Closest && Animal.NextWalk - Time > 2500))
			return;

		float Angle = Closest ? (float)std::atan2(At.Y - Closest->Y, At.X - Closest->X) + FishBots::RandomRange(-0.6f, 0.6f) : FishBots::RandomRange(0.f, 6.283f);
		float Far = Closest ? FishBots::RandomRange(1200.f, 2000.f) : FishBots::RandomRange(500.f, 1500.f);
		auto Goal = At;
		Goal.X += std::cos(Angle) * Far;
		Goal.Y += std::sin(Angle) * Far;
		float Speed = SetGait(Animal, Closest != nullptr);

		// It gets there first, and then looks around for a while.
		Animal.NextWalk = Time + (Closest ? 2500 : (ULONGLONG)(Far / Speed * 1000.f + FishBots::RandomRange(2000.f, 8000.f)));

		int Result = FindGround(Animal.Actor, Goal) ? FishBots::Native::MoveToLocation(Controller, Goal, true) : -1;

		if (!Result && (Closest || Animal.Stuck > 0 || !Animal.Walks)) // no way there on the navmesh, or no navmesh
			Result = 10 + FishBots::Native::MoveToLocation(Controller, Goal, false);

		if (Result == 2 || Result == 12)
		{
			Animal.SentAt = Time;
			Animal.SentFrom = At;
			Animal.Goal = Goal;
		}

		static FLogBudget Budget{ 30 };

		if (++Animal.Walks <= 3 && Budget.Take())
			LOG_INFO(LogDev, "Animals: walk {} of {} ({:.0f} cm{}): {}.", Animal.Walks, Animal.Actor->GetName(), Far, Closest ? ", away from a player" : "",
				Result == -1 ? "no open ground there" : Result == 2 ? "on its way" : Result == 12 ? "on its way without a path" : "refused");
	}

	inline std::vector<FAnimal> Animals;

	// No walks and no pushing for a moment, as something threw it.
	inline void Rest(AActor* Actor, ULONGLONG Length)
	{
		for (auto& Animal : Animals)
		{
			if (Animal.Actor != Actor)
				continue;

			Animal.SentAt = 0;
			Animal.NextWalk = GetTickCount64() + Length;
			Animal.ScaredUntil = GetTickCount64() + 12000;
			Animal.bOurs = true; // its own brain doesn't react to it
		}
	}

	// The game state moves all characters from one central place, and switches off each one's own movement tick for that
	// (FortniteChar.CentralCharMovementTick). When an animal's controller asks for nothing, push it towards the goal ourselves.
	// When even that does nothing, give it its own tick back.
	constexpr int CentralOffset = 0xF80; // of the game state in the movement component, while it does the moving
	constexpr int TickTargetOffset = 0x58; // PrimaryComponentTick.Target in the movement component

	inline void PushOn(FAnimal& Animal)
	{
		static FishBots::FnCall Push("/Script/Engine.Pawn.AddMovementInput");

		if (!Animal.SentAt || Animal.Stuck < 2)
			return;

		auto At = Animal.Actor->GetActorLocation();
		double X = Animal.Goal.X - At.X, Y = Animal.Goal.Y - At.Y, Length = std::sqrt(X * X + Y * Y);

		if (Length < 100)
			return;

		FVector Direction{};
		Direction.X = X / Length;
		Direction.Y = Y / Length;
		Push.Reset().Set<FVector>("WorldDirection", Direction).Set<float>("ScaleValue", 1.f).Set<bool>("bForce", true).Call(Animal.Actor);
	}

	inline void KeepLegsOn()
	{
		static FishBots::FnCall Ticks("/Script/Engine.ActorComponent.IsComponentTickEnabled"), SetTicks("/Script/Engine.ActorComponent.SetComponentTickEnabled");
		static int Looks = 0, Off = 0, Freed = 0;
		static auto LeaveCentral = (void(__fastcall*)(UObject* Movement, UObject* Manager))RvaOnBuild(26.30, 0x1A33304);
		static ULONGLONG NextLog = 0;

		if (!Ticks.IsValid() || !SetTicks.IsValid())
			return;

		for (auto& Animal : Animals)
		{
			auto Item = GetItemByIndex(Animal.Index);

			if (!Item || Item->Object != Animal.Actor || Item->SerialNumber != Animal.Serial || Animal.Actor->IsActorBeingDestroyed())
				continue;

			int Offset = Animal.Actor->GetOffset("CharacterMovement", false);
			auto Movement = Offset != -1 ? Animal.Actor->Get<UObject*>(Offset) : nullptr;

			if (!Movement)
				continue;

			++Looks;
			auto Manager = Movement->Get<UObject*>(CentralOffset);

			if (Animal.Stuck >= 3 && Manager && Manager == (UObject*)GetWorld()->GetGameState())
			{
				// An animal is taken over before its own tick was ever set up, so that doesn't know its component yet. The game
				// crashes on the next frame if it stays empty.
				auto& TickTarget = Movement->Get<UObject*>(TickTargetOffset);

				if (!TickTarget)
					TickTarget = Movement;

				if (TickTarget != Movement)
					continue;

				LOG_INFO(LogDev, "Animals: giving {} its own movement tick.", Animal.Actor->GetName());
				LeaveCentral(Movement, Manager);
				++Freed;
			}

			PushOn(Animal);

			if (Ticks.Reset().Call(Movement) && !Ticks.Get<bool>("ReturnValue", true))
			{
				++Off;
				SetTicks.Reset().Set("bEnabled", true).Call(Movement);
			}
		}

		if (Looks && GetTickCount64() > NextLog)
		{
			NextLog = GetTickCount64() + 30000;
			LOG_INFO(LogDev, "Animals: legs were off in {} of {} looks, taken out of the central tick {} times.", Off, Looks, Freed);
			Looks = Off = Freed = 0;
		}
	}

	inline void TickUnguarded()
	{
		static bool bRead = false;
		static ULONGLONG RequestedAt = 0;
		static int Total = 0, Wanted = -1;
		static FVector WantedAt{};
		auto Time = GetTickCount64();
		auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());

		if (!GameState || !LivingWorld26::bStarted)
			return;

		if (!bRead) // before anybody joins
		{
			bRead = true;
			LoadKinds();
			return;
		}

		auto Players = GameState->GetGamePhase() < EAthenaGamePhase::Warmup ? std::vector<FVector>() : Vehicles26::GetPlayerLocations();

		if (Players.empty())
			return;

		// Bots are recognised by their controllers when they show up, so not before all of them are there.
		if (Kinds.empty() || GameState->GetGamePhase() < EAthenaGamePhase::SafeZones || FishBots::NativeAI::HasPending())
			return;

		static auto PawnClass = FindObject<UClass>(L"/Script/FortniteGame.FortPawn");

		if (Wanted != -1)
		{
			auto Pawns = UGameplayStatics::GetAllActorsOfClass(GetWorld(), PawnClass);
			AActor* Found = nullptr;

			for (int i = 0; i < Pawns.Num() && !Found; ++i)
			{
				auto Pawn = Pawns.at(i);

				if (Pawn && Vehicles26::Distance(Pawn->GetActorLocation(), WantedAt) < 1500 && ((UObject*)Pawn->ClassPrivate)->GetName().find("PlayerPawn") == std::string::npos
					&& std::none_of(Animals.begin(), Animals.end(), [&](const FAnimal& Animal) { return Animal.Actor == Pawn; }))
					Found = Pawn;
			}

			Pawns.Free();
			auto& Kind = Kinds[Wanted];

			if (Found)
			{
				Animals.push_back({ Found, Found->InternalIndex, Vehicles26::GetSerial(Found), Kind.Name });
				AI26::RegisterInvoker(Found);
				Wanted = -1;

				if (Kind.Made++ < 3)
					LOG_INFO(LogDev, "Animals: {} is {} at {:.0f} {:.0f} {:.0f}.", Kind.Name, Found->GetName(), (double)WantedAt.X, (double)WantedAt.Y, (double)WantedAt.Z);
			}
			else if (Time - RequestedAt > 10000)
			{
				Wanted = -1;
				LOG_WARN(LogDev, "Animals: asked for {}, but nothing came.", Kind.Name);
			}

			return;
		}

		std::erase_if(Animals, [&](const FAnimal& Animal) {
			auto Item = GetItemByIndex(Animal.Index);

			if (!Item || Item->Object != Animal.Actor || Item->SerialNumber != Animal.Serial || Animal.Actor->IsActorBeingDestroyed())
				return true;

			auto At = Animal.Actor->GetActorLocation();

			if (std::any_of(Players.begin(), Players.end(), [&](const FVector& Player) { return Vehicles26::Distance(Player, At) < RemoveDistance; }))
				return false;

			Animal.Actor->K2_DestroyActor();
			return true;
		});

		for (auto& Animal : Animals)
			Walk(Animal, Players, Time);

		if (Animals.size() >= MostAtOnce || Total >= MostPerMatch || Time - RequestedAt < 4000)
			return;

		std::vector<int> Working;

		for (int i = 0; i < (int)Kinds.size(); ++i)
		{
			if (Kinds[i].Made > 0 || Kinds[i].Requests < 2) // two tries for each
				Working.push_back(i);
		}

		if (Working.empty())
		{
			LOG_WARN(LogDev, "Animals: none of the {} kinds can be spawned, giving up.", Kinds.size());
			Kinds.clear();
			return;
		}

		RequestedAt = Time;
		FVector At{};
		auto Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), AFortPlayerControllerAthena::StaticClass());
		AActor* Anyone = Controllers.Num() > 0 ? Controllers.at(0) : (AActor*)GetWorld()->GetGameMode(); // Nobody plays in a test match.
		Controllers.Free();

		if (!Anyone || !FindPlace(Players, Anyone, At))
			return;

		int Chosen = Working[rand() % Working.size()];
		++Kinds[Chosen].Requests;

		if (!Request(Kinds[Chosen], At))
		{
			LOG_WARN(LogDev, "Animals: the AI spawner refused {}.", Kinds[Chosen].Name);
			return;
		}

		++Total;
		Wanted = Chosen;
		WantedAt = At;
	}

	inline void Tick()
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noanimals") != std::string::npos;
		static ULONGLONG Next = 0;

		if (bOff || bFailed || !RvaOnBuild(26.30, 1))
			return;

		void* Address = nullptr;

		if (GetTickCount64() < Next)
		{
			if (!FishBots::RunGuarded([](void*) { KeepLegsOn(); }, nullptr, &Address))
			{
				bFailed = true;
				LOG_ERROR(LogDev, "Animals: caught a crash at exe+0x{:x} while keeping their legs on.", __int64(Address) - __int64(GetModuleHandleW(0)));
			}

			return;
		}

		Next = GetTickCount64() + 1000;

		if (!FishBots::RunGuarded([](void*) { TickUnguarded(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "Animals: caught a crash at exe+0x{:x}, so there are none this time.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}
	}
}
