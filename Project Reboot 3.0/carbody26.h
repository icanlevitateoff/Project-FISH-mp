#pragma once

// 22.40 and up: getting out of a car, and what a car's body stops. Used by the server and by the player's game (console part).
//  - ServerAttemptExitVehicle, which the player's game sends to get out, does nothing in 26.30 and 27.11. The function that really takes
//    a player out (ServerOnExitVehicle) works, so call that.
//  - Players, animals and shots go through the living world's cars. What a body stops isn't sent from the server to the players,
//    so both sides look at it, write it down, and make cars solid for players if nothing on them is.

#include "reboot.h"
#include "selftest.h"
#include "GameplayStatics.h"
#include "KismetStringLibrary.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace CarBody26
{
	inline bool IsSupported()
	{
		return HasServerFixes(); // nothing in here needs an address
	}

	// The car a player sits in, or null.
	inline AActor* GetCar(UObject* Pawn)
	{
		static auto CarClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");
		static auto AttachFn = FindObject<UFunction>(L"/Script/Engine.Actor.GetAttachParentActor");
		struct { AActor* ReturnValue; uint8 Pad[24]; } Params{};

		if (!Pawn || !CarClass || !AttachFn || AttachFn->GetPropertiesSize() > (int)sizeof(Params))
			return nullptr;

		Pawn->ProcessEvent(AttachFn, &Params);
		return Params.ReturnValue && Params.ReturnValue->IsA(CarClass) ? Params.ReturnValue : nullptr;
	}

	// Server: called for every request of a player's game.
	inline void WatchExit(UObject* Object, UFunction* Function)
	{
		static bool bSupported = IsSupported();
		static UFunction* RequestFn = nullptr;
		static ULONGLONG NextFind = 0;

		if (!bSupported)
			return;

		if (!RequestFn)
		{
			if (GetTickCount64() < NextFind)
				return;

			NextFind = GetTickCount64() + 10000;

			for (auto Class : { L"FortPlayerController", L"FortPlayerControllerGameplay", L"FortPlayerControllerZone", L"FortPlayerControllerAthena" })
			{
				if (!RequestFn)
					RequestFn = FindObject<UFunction>((std::wstring(L"/Script/FortniteGame.") + Class + L".ServerAttemptExitVehicle").c_str());
			}

			if (!RequestFn)
				return;
		}

		if (Function != RequestFn || !Object)
			return;

		auto Pawn = SelfTest::GetObjectProp(Object, "Pawn");
		SelfTest::Params Exit("/Script/FortniteGame.FortPlayerPawn.ServerOnExitVehicle");
		static int Logged = 0;

		if (!Pawn || !Exit.Fn)
			return;

		auto Car = GetCar(Pawn);
		Exit.Set<uint8>("ExitForceBehavior", 2).Call(Pawn); // ForceAlways

		if (Logged++ < 40)
			LOG_INFO(LogDev, "Vehicles: {} asked to get out of {}: the game took them out of {}, now in {}.", Pawn->GetName(), Car ? Car->GetName() : "nothing",
				Exit.Get<UObject*>("ReturnValue", nullptr) ? Exit.Get<UObject*>("ReturnValue", nullptr)->GetName() : "nothing", GetCar(Pawn) ? GetCar(Pawn)->GetName() : "nothing");
	}

	constexpr int PawnChannel = 2;

	// Finds the open ground above or below a place. Set by the server (animals26.h).
	inline bool (*FindGround)(AActor* Anyone, FVector& At) = nullptr;

	struct FRider
	{
		int Index = -1;
		AActor* Car = nullptr;
		int CarIndex = -1;
		AActor* LastCar = nullptr; // to see if it stays
		ULONGLONG LeftAt = 0;
		int Checks = 0;

		// Server: where the car was the last time the player sat in it, and how often either was brought back up.
		FVector RideAt{};
		FRotator RideRotation{};
		int CarLifts = 0, PawnLifts = 0;

		// Server: how long the car has been lying on its roof, and where it was when that began.
		ULONGLONG RoofSince = 0;
		FVector RoofAt{};

		// The player's body as it was before getting in.
		bool bKnown = false, bActorCollision = true;
		int Mode = 0;
		std::string Responses;
	};

	inline std::string GetResponses(UObject* Component);

	// Server: the game removes a car some seconds after it was left (03:40 on 25 December). Keep it. bAgain: also stop a
	// countdown that runs already.
	inline void KeepCar(AActor* Car, bool bAgain)
	{
		static int UseOffset = Car->GetOffset("bUseOverrideDespawnTime", false), TimeOffset = Car->GetOffset("OverrideDespawnTime", false);
		static int UsualOffset = Car->GetOffset("DespawnTime", false);
		static int Logged = 0;

		if (Logged++ < 3)
			LOG_INFO(LogDev, "Vehicles: {} goes away after {} s, own time {} s.", Car->GetName(), UsualOffset != -1 ? Car->Get<float>(UsualOffset) : -1.f, TimeOffset != -1 ? Car->Get<float>(TimeOffset) : -1.f);

		if (UseOffset != -1 && TimeOffset != -1)
		{
			Car->Get<float>(TimeOffset) = 100000.f;
			Car->SetBitfieldValue(UseOffset, GetFieldMask(Car->GetProperty("bUseOverrideDespawnTime", false)), true);
		}

		if (bAgain)
			SelfTest::Params("/Script/Engine.Actor.SetLifeSpan").Set<float>("InLifespan", 0.f).Call(Car);
	}

	inline UObject* GetCapsule(UObject* Pawn)
	{
		static auto PrimitiveClass = FindObject<UClass>(L"/Script/Engine.PrimitiveComponent");
		auto Capsule = SelfTest::GetObjectProp(Pawn, "CapsuleComponent");
		return Capsule && PrimitiveClass && Capsule->IsA(PrimitiveClass) ? Capsule : nullptr;
	}

	// Server: the first thing a body would stop at between two places. The car and its rider don't count.
	inline bool Trace(AActor* Pawn, AActor* Car, const FVector& From, const FVector& To, FVector& Point, FVector& Normal)
	{
		static SelfTest::Params Call("/Script/Engine.KismetSystemLibrary.LineTraceSingleByProfile");
		static auto Library = FindObject<UObject>("/Script/Engine.Default__KismetSystemLibrary");
		static int NormalOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactNormal", false), PointOffset = FindOffsetStruct("/Script/Engine.HitResult", "ImpactPoint", false);
		static int HitOffset = FindOffsetStruct("/Script/Engine.KismetSystemLibrary.LineTraceSingleByProfile", "OutHit", false);
		static FName Profile = UKismetStringLibrary::Conv_StringToName(L"Pawn");
		AActor* Ignored[2] = { Pawn, Car };
		TArray<AActor*> Ignore;
		Ignore.Data = Ignored;
		Ignore.ArrayNum = Ignore.ArrayMax = Car ? 2 : 1;

		if (!Call.Fn || !Library || HitOffset == -1 || NormalOffset <= 0 || PointOffset <= 0)
			return false;

		std::fill(Call.Data.begin(), Call.Data.end(), (uint8)0);
		Call.Set<UObject*>("WorldContextObject", Pawn).Set("Start", From).Set("End", To).Set<int>("ProfileName", Profile.ComparisonIndex.Value) // 4 bytes in 26.30
			.Set("ActorsToIgnore", Ignore).Set("bIgnoreSelf", true).Call(Library);

		if (!Call.Get<bool>("ReturnValue", false))
			return false;

		auto Hit = Call.Data.data() + HitOffset;
		Point = *(FVector*)(Hit + PointOffset);
		Normal = *(FVector*)(Hit + NormalOffset);
		return true;
	}

	// Server: true if something came down through a floor: it's well below where the car was, and there is a floor above it.
	inline bool FellThrough(AActor* Pawn, AActor* Car, const FVector& Ride, const FVector& At)
	{
		FVector Point{}, Normal{};
		return At.Z < Ride.Z - 300 && Trace(Pawn, Car, FVector{ At.X, At.Y, Ride.Z + 100 }, At, Point, Normal) && Normal.Z > 0.5 && Point.Z > At.Z + 150;
	}

	// Server: puts a player on the floor next to where the car was, or else on top of it.
	inline bool PutBeside(AActor* Pawn, AActor* Car, const FVector& Ride)
	{
		auto Rotation = Pawn->GetActorRotation();
		FVector Middle{ Ride.X, Ride.Y, Ride.Z + 100 }, Point{}, Normal{};

		for (double Away : { 260.0, 380.0 })
		{
			for (int i = 0; i < 8; ++i)
			{
				double Angle = i * 0.785398163;
				FVector Side = Middle;
				Side.X += (decltype(Side.X))(Away * std::cos(Angle));
				Side.Y += (decltype(Side.Y))(Away * std::sin(Angle));

				// No wall in between, and a floor to stand on at about the car's height.
				if (Trace(Pawn, Car, Middle, Side, Point, Normal) || !Trace(Pawn, Car, Side, FVector{ Side.X, Side.Y, Side.Z - 350 }, Point, Normal) || Normal.Z < 0.7)
					continue;

				if (Pawn->TeleportTo(FVector{ Point.X, Point.Y, Point.Z + 105 }, Rotation))
					return true;
			}
		}

		return Pawn->TeleportTo(FVector{ Ride.X, Ride.Y, Ride.Z + 250 }, Rotation);
	}

	// Server: getting out inside a building can put the player under its floor, and the car can sink through it (17:29 on
	// 26 December: they swam in the sea below the map). Brings both back up in the first seconds.
	inline void WatchFloor(AActor* Pawn, FRider& Rider, ULONGLONG Since)
	{
		auto Car = Rider.LastCar && GetObjectByIndex(Rider.CarIndex) == Rider.LastCar && !Rider.LastCar->IsActorBeingDestroyed() ? Rider.LastCar : nullptr;

		if (Car && Since < 6000 && Rider.CarLifts < 2)
		{
			auto At = Car->GetActorLocation();

			if (FellThrough(Pawn, Car, Rider.RideAt, At))
			{
				++Rider.CarLifts;
				bool bDone = Car->TeleportTo(FVector{ Rider.RideAt.X, Rider.RideAt.Y, Rider.RideAt.Z + 30 }, Rider.RideRotation);
				LOG_WARN(LogDev, "Vehicles: {} sank {:.0f} cm through the floor {} ms after {} left it, lifted back up: {}.", Car->GetName(), (double)(Rider.RideAt.Z - At.Z), Since, Pawn->GetName(), bDone);
			}
		}

		if (Since < 3000 && Rider.PawnLifts < 3)
		{
			auto At = Pawn->GetActorLocation();

			if (FellThrough(Pawn, Car, Rider.RideAt, At))
			{
				++Rider.PawnLifts;
				bool bDone = PutBeside(Pawn, Car, Rider.RideAt);
				auto Now = Pawn->GetActorLocation();
				LOG_WARN(LogDev, "Vehicles: {} got out under the floor, {:.0f} cm below the car, {} ms ago; put back {}, now {:.0f} cm above where the car was.", Pawn->GetName(), (double)(Rider.RideAt.Z - At.Z), Since, bDone, (double)(Now.Z - Rider.RideAt.Z));
			}
		}
	}

	// Server: a car that ends up on its roof throws everybody out after a moment (FISH, 2 January). Called for each player in it.
	inline void WatchRoof(UObject* Pawn, AActor* Car, FRider& Rider)
	{
		static bool bOff = std::string(GetCommandLineA()).find("-noroofexit") != std::string::npos;
		constexpr double Radian = 0.017453292519943295;
		double Up = std::cos((double)Rider.RideRotation.Pitch * Radian) * std::cos((double)Rider.RideRotation.Roll * Radian); // 1 upright, 0 on its side, -1 on its roof
		auto Time = GetTickCount64();
		double X = (double)(Rider.RideAt.X - Rider.RoofAt.X), Y = (double)(Rider.RideAt.Y - Rider.RoofAt.Y), Z = (double)(Rider.RideAt.Z - Rider.RoofAt.Z);

		// Rolling over on the way is fine, and so is a loop through the air: it has to lie still.
		if (bOff || Up > -0.3 || !Rider.RoofSince || X * X + Y * Y + Z * Z > 150.0 * 150.0)
		{
			Rider.RoofSince = bOff || Up > -0.3 ? 0 : Time;
			Rider.RoofAt = Rider.RideAt;
			return;
		}

		if (Time - Rider.RoofSince < 1500)
			return;

		static FLogBudget Budget{ 20 };
		SelfTest::Params Exit("/Script/FortniteGame.FortPlayerPawn.ServerOnExitVehicle");
		Rider.RoofSince = Time; // again if they're still in it
		bool bCalled = Exit.Fn && Exit.Set<uint8>("ExitForceBehavior", 2 /* ForceAlways */).Call(Pawn);

		if (Budget.Take())
			LOG_INFO(LogDev, "Vehicles: {} lies on its roof (pitch {:.0f}, roll {:.0f}), so {} is out: asked {}, now in {}.", Car->GetName(), (double)Rider.RideRotation.Pitch, (double)Rider.RideRotation.Roll, Pawn->GetName(),
				bCalled, GetCar(Pawn) ? GetCar(Pawn)->GetName() : "nothing");
	}

	// Both sides. A player's body is switched off while they sit in a car, and a bike that threw its rider off didn't switch it on
	// again: the rider fell through the map. Remembers the body from before and puts it back after the ride.
	inline void WatchRider(UObject* Pawn, FRider& Rider, UObject* Controller)
	{
		auto Capsule = GetCapsule(Pawn);

		if (!Capsule)
			return;

		if (Rider.Index != Pawn->InternalIndex)
		{
			Rider = {};
			Rider.Index = Pawn->InternalIndex;
		}

		static int Logged = 0;
		auto Car = GetCar(Pawn);
		SelfTest::Params ActorCollision("/Script/Engine.Actor.GetActorEnableCollision"), Enabled("/Script/Engine.PrimitiveComponent.GetCollisionEnabled");

		if (Car)
		{
			if (Controller)
			{
				Rider.RideAt = Car->GetActorLocation();
				Rider.RideRotation = Car->GetActorRotation();
			}

			if (Rider.Car == Car)
			{
				if (Controller)
					WatchRoof(Pawn, Car, Rider);

				return;
			}

			Rider.RoofSince = 0;

			Rider.Car = Car;
			Rider.CarIndex = Car->InternalIndex;
			Rider.LeftAt = 0;

			// The server only takes a driver's word for where the car is when it's theirs.
			if (Controller)
			{
				static int OwnerOffset = Car->GetOffset("Owner", false);
				KeepCar(Car, false);
				bool bFree = OwnerOffset != -1 && !Car->Get<AActor*>(OwnerOffset);

				if (bFree)
					Car->SetOwner((AActor*)Controller);

				if (Logged++ < 60)
					LOG_INFO(LogDev, "Vehicles: {} is in {}{}.", Pawn->GetName(), Car->GetName(), bFree ? " and drives it" : "");
			}

			return;
		}

		if (Rider.Car)
		{
			if (Controller && GetObjectByIndex(Rider.CarIndex) == Rider.Car)
			{
				static int OwnerOffset = Rider.Car->GetOffset("Owner", false);

				if (OwnerOffset != -1 && Rider.Car->Get<AActor*>(OwnerOffset) == Controller)
					Rider.Car->SetOwner(nullptr);
			}

			Rider.LastCar = Rider.Car;
			Rider.Car = nullptr;
			Rider.LeftAt = GetTickCount64();
			Rider.Checks = 0;
			Rider.CarLifts = Rider.PawnLifts = 0;

			if (Controller)
			{
				auto At = ((AActor*)Pawn)->GetActorLocation();
				LOG_INFO(LogDev, "Vehicles: the car was at {:.0f} {:.0f} {:.0f}, {} gets out at {:.0f} {:.0f} {:.0f}.", (double)Rider.RideAt.X, (double)Rider.RideAt.Y, (double)Rider.RideAt.Z, Pawn->GetName(), (double)At.X, (double)At.Y, (double)At.Z);
			}
		}

		ActorCollision.Call(Pawn);
		Enabled.Call(Capsule);
		bool bActor = ActorCollision.Get<bool>("ReturnValue", true);
		int Mode = Enabled.Get<uint8>("ReturnValue", 0);

		if (!Rider.LeftAt)
		{
			// Skydiving and the like change it too, so always the latest.
			if (static ULONGLONG Next = 0; !Rider.bKnown || GetTickCount64() >= Next)
			{
				Next = GetTickCount64() + 1000;
				Rider.bKnown = true;
				Rider.bActorCollision = bActor;
				Rider.Mode = Mode;
				Rider.Responses = GetResponses(Capsule);
			}

			return;
		}

		auto Since = GetTickCount64() - Rider.LeftAt;

		if (Controller && Rider.LastCar && GetObjectByIndex(Rider.CarIndex) != Rider.LastCar)
		{
			LOG_WARN(LogDev, "Vehicles: the car {} left is gone after {} ms.", Pawn->GetName(), Since);
			Rider.LastCar = nullptr;
		}

		// The game gets a moment to do it itself; then one more look, in case it changed its mind.
		if (Rider.bKnown && (Rider.Checks == 0 && Since > 150 || Rider.Checks == 1 && Since > 1000))
		{
			++Rider.Checks;

			if (Controller && Rider.LastCar && GetObjectByIndex(Rider.CarIndex) == Rider.LastCar)
				KeepCar(Rider.LastCar, true);

			auto Responses = GetResponses(Capsule);
			bool bChanged = bActor != Rider.bActorCollision || Mode != Rider.Mode || Responses != Rider.Responses;

			if (Logged++ < 60)
				LOG_INFO(LogDev, "Vehicles: {} left a car {} ms ago, body {} / {} / {}{}.", Pawn->GetName(), Since, bActor, Mode, Responses,
					bChanged ? std::format(", putting back {} / {} / {}", Rider.bActorCollision, Rider.Mode, Rider.Responses) : ", as it was");

			if (bChanged)
			{
				SelfTest::Params SetActor("/Script/Engine.Actor.SetActorEnableCollision"), SetEnabled("/Script/Engine.PrimitiveComponent.SetCollisionEnabled");
				SelfTest::Params SetResponse("/Script/Engine.PrimitiveComponent.SetCollisionResponseToChannel");
				SetActor.Set<bool>("bNewActorEnableCollision", Rider.bActorCollision).Call(Pawn);
				SetEnabled.Set<uint8>("NewType", Rider.Mode).Call(Capsule);

				for (int i = 0; i < 32; ++i)
				{
					if (Responses[i] != Rider.Responses[i] && Rider.Responses[i] != '?')
						SetResponse.Set<uint8>("Channel", i).Set<uint8>("NewResponse", Rider.Responses[i] == 'b' ? 2 : Rider.Responses[i] == 'o' ? 1 : 0).Call(Capsule);
				}
			}
		}

		if (Controller)
			WatchFloor((AActor*)Pawn, Rider, Since);

		// Server: fell through the ground after all.
		if (Controller && FindGround && Rider.Checks >= 1 && Since < 8000)
		{
			auto At = ((AActor*)Pawn)->GetActorLocation();
			auto Ground = At;

			if (At.Z < Rider.RideAt.Z - 600 && FindGround((AActor*)Pawn, Ground) && Ground.Z > At.Z + 400)
			{
				LOG_WARN(LogDev, "Vehicles: {} is {:.0f} cm below the ground after a ride, putting them on top.", Pawn->GetName(), (double)(Ground.Z - At.Z));
				Ground.Z += 200;
				((AActor*)Pawn)->TeleportTo(Ground, ((AActor*)Pawn)->GetActorRotation());
				Rider.LeftAt = GetTickCount64() - 1500; // look again
			}
		}

		if (Since > 45000)
			Rider.LeftAt = 0;
	}

	// Server.
	template <typename T>
	inline void TickRiders(T* Driver)
	{
		static std::map<UObject*, FRider> Riders;
		static ULONGLONG Next = 0;

		if (!IsSupported() || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 100;
		auto& Connections = Driver->GetClientConnections();

		for (int i = 0; i < Connections.Num(); ++i)
		{
			auto Controller = Connections.at(i) ? (UObject*)Connections.at(i)->GetPlayerController() : nullptr;

			if (auto Pawn = Controller ? SelfTest::GetObjectProp(Controller, "Pawn") : nullptr)
				WatchRider(Pawn, Riders[Pawn], Controller);
		}
	}

	// The player's game.
	inline void TickLocalRider()
	{
		static FRider Rider;
		static ULONGLONG Next = 0;

		if (!IsSupported() || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 100;

		if (auto Pawn = SelfTest::GetLocalPawn())
			WatchRider(Pawn, Rider, nullptr);
	}

	// One letter for each of the 32 channels: i(gnores), o(verlaps), b(locks).
	inline std::string GetResponses(UObject* Component)
	{
		SelfTest::Params Response("/Script/Engine.PrimitiveComponent.GetCollisionResponseToChannel");
		std::string Text;

		for (int i = 0; i < 32; ++i)
		{
			Response.Set<uint8>("Channel", i).Call(Component);
			int Value = Response.Get<uint8>("ReturnValue", 3);
			Text += Value > 2 ? '?' : "iob"[Value];
		}

		return Text;
	}

	inline void CheckCar(AActor* Car)
	{
		static std::map<UObject*, int> LoggedOf; // by class
		static auto ComponentsFn = FindObject<UFunction>(L"/Script/Engine.Actor.K2_GetComponentsByClass");
		struct { UClass* ComponentClass; TArray<UObject*> ReturnValue; } Components{ FindObject<UClass>(L"/Script/Engine.PrimitiveComponent") };

		if (!ComponentsFn || !Components.ComponentClass)
			return;

		Car->ProcessEvent(ComponentsFn, &Components);
		bool bLog = LoggedOf[(UObject*)Car->ClassPrivate]++ < 1 && LoggedOf.size() <= 12, bSolid = false;
		auto Root = SelfTest::GetObjectProp(Car, "RootComponent");
		SelfTest::Params Enabled("/Script/Engine.PrimitiveComponent.GetCollisionEnabled"), Profile("/Script/Engine.PrimitiveComponent.GetCollisionProfileName");
		SelfTest::Params ActorEnabled("/Script/Engine.Actor.GetActorEnableCollision");
		ActorEnabled.Call(Car);

		if (bLog)
			LOG_INFO(LogDev, "Car body: {}, collision {}, {} parts.", Car->GetName(), ActorEnabled.Get<bool>("ReturnValue", false), Components.ReturnValue.Num());

		for (int i = 0; i < Components.ReturnValue.Num(); ++i)
		{
			auto Component = Components.ReturnValue.at(i);

			if (!Component || !Enabled.Call(Component))
				continue;

			int Mode = Enabled.Get<uint8>("ReturnValue", 0); // 0 none, 1 query, 2 physics, 3 both

			if (!Mode)
				continue;

			auto Responses = GetResponses(Component);
			bSolid = bSolid || Mode != 2 && Responses[PawnChannel] == 'b';

			if (bLog)
			{
				Profile.Call(Component);
				LOG_INFO(LogDev, "Car body:   {}{}, mode {}, profile {}, {}.", Component->GetName(), Component == Root ? " (root)" : "", Mode, Profile.Get<FName>("ReturnValue").ToString(), Responses);
			}
		}

		Components.ReturnValue.FreeEngine();
		static auto PrimitiveClass = FindObject<UClass>(L"/Script/Engine.PrimitiveComponent");

		if (bSolid || !Root || !Root->IsA(PrimitiveClass))
			return;

		SelfTest::Params SetResponse("/Script/Engine.PrimitiveComponent.SetCollisionResponseToChannel");
		SetResponse.Set<uint8>("Channel", PawnChannel).Set<uint8>("NewResponse", 2).Call(Root);

		if (bLog)
			LOG_INFO(LogDev, "Car body: nothing on {} stopped players, so its body does now: {}.", Car->GetName(), GetResponses(Root));
	}

	// Both sides, any time: looks at each car once, a moment after it's there.
	inline void Tick()
	{
		static bool bOff = !IsSupported() || std::string(GetCommandLineA()).find("-nocarbody") != std::string::npos;
		static ULONGLONG Next = 0;
		static std::map<AActor*, std::pair<int, int>> Seen; // its index, and how often it was seen

		if (bOff || GetTickCount64() < Next)
			return;

		Next = GetTickCount64() + 1500;
		static auto CarClass = FindObject<UClass>(L"/Script/FortniteGame.FortAthenaVehicle");

		if (!CarClass || !GetWorld())
			return;

		auto Cars = UGameplayStatics::GetAllActorsOfClass(GetWorld(), CarClass);

		for (int i = 0; i < Cars.Num(); ++i)
		{
			auto Car = Cars.at(i);

			if (!Car)
				continue;

			auto& [Index, Times] = Seen[Car];

			if (Index != Car->InternalIndex)
			{
				Index = Car->InternalIndex;
				Times = 0;
			}

			if (++Times == 2)
				CheckCar(Car);
		}

		Cars.Free();
	}
}
