#pragma once

// Fortnite's own bot AI for FishBots (26.x and up).
//
// The game ships Epic's complete bot AI: the Phoebe spawner data lists the bot's controller and pawn classes, its
// skill sets (aiming, looting, building, movement...), its starting abilities and items, and the behaviour tree that
// drives it. Epic's spawner service for it does not work on our server, so we build the bot the same way by hand:
//
//   1. Turn the Phoebe spawner data into its component list (FortAthenaAISpawnerData.CreateComponentListFromClass).
//   2. Spawn the controller and pawn classes the SpawnParams component names, through our normal SpawnBot (so names,
//      teams, kill feed, player count and the bus keep working the same way).
//   3. Copy the skill sets onto the controller, give the abilities and items, and run the behaviour tree.
//
// Our own brain (fishbots_brain.h) stays as the fallback: if any step fails on this build, or the native bots stand
// still after landing, the bots are ours again and the log says which step failed.
//
// Everything is called through reflection, by name, so nothing here depends on the build's memory layout.

#include "fishbots.h"

namespace FishBots
{
	namespace NativeAI
	{
		inline bool bEnabled = true; // Use Fortnite's own bot AI where it works (GUI and `cheat bots native on|off`).
		inline bool bGaveUp = false; // Set once it failed on this build; cleared by turning it on again.
		inline int Failures = 0;
		inline int Spawned = 0;
		inline std::string LastError;

		inline bool IsSupportedBuild() { return Fortnite_Version >= 26; }

		inline bool IsActive() { return bEnabled && !bGaveUp && IsSupportedBuild(); }

		inline void Fail(const std::string& Why)
		{
			LastError = Why;

			if (++Failures >= 3 && !bGaveUp)
			{
				bGaveUp = true;
				LOG_WARN(LogBots, "FishBots: Fortnite's own bot AI failed 3 times ({}); using our bots for this session.", Why);
			}
			else
			{
				LOG_WARN(LogBots, "FishBots: Fortnite's own bot AI: {}; spawning one of ours instead.", Why);
			}
		}

		// Classes moved from FortniteGame to the FortniteAI module over the seasons.
		inline UClass* FindScriptClass(const std::string& Name)
		{
			if (auto Class = FindObject<UClass>("/Script/FortniteAI." + Name))
				return Class;

			return FindObject<UClass>("/Script/FortniteGame." + Name);
		}

		inline std::string FindFnPath(const std::string& Module, const std::string& ClassAndFn)
		{
			std::string Path = "/Script/" + Module + "." + ClassAndFn;
			return FindObject<UFunction>(Path) ? Path : "";
		}

		inline std::string FindAIFnPath(const std::string& ClassAndFn)
		{
			auto Path = FindFnPath("FortniteAI", ClassAndFn);
			return Path.empty() ? FindFnPath("FortniteGame", ClassAndFn) : Path;
		}

		// True if the object's class, or one of its parents, has a name containing Part.
		inline bool ClassNameHas(UObject* Object, const std::string& Part)
		{
			if (!Object)
				return false;

			for (UStruct* Struct = Object->ClassPrivate; Struct; Struct = Struct->GetSuperStruct())
			{
				if (Struct->GetName().find(Part) != std::string::npos)
					return true;
			}

			return false;
		}

		inline UClass* LoadBlueprintClass(const wchar_t* Path)
		{
			static auto BlueprintGeneratedClassClass = FindObject<UClass>(L"/Script/Engine.BlueprintGeneratedClass");
			return LoadObject<UClass>(Path, BlueprintGeneratedClassClass);
		}

		inline UClass* GetSpawnerDataClass()
		{
			static UClass* Class = nullptr;
			static int ClassIndex = -1;

			if (IsLive(Class, ClassIndex))
				return Class;

			bool bLostBefore = Class != nullptr;
			Class = LoadBlueprintClass(L"/Game/Athena/AI/Phoebe/BP_AISpawnerData_Phoebe.BP_AISpawnerData_Phoebe_C");
			ClassIndex = Class ? Class->InternalIndex : -1;

			if (!Class)
				return nullptr;

			// Keep it for as long as the server runs. Each bot's perk list holds raw pointers to perk objects that only
			// this class keeps alive (through its perks component), and the GC doesn't know about those lists. When a GC
			// freed the class between bots, the behaviour tree crashed the server on a dead perk after the bus.
			Class->AddToRoot();

			// A normal reference as well, in case this engine version keeps its roots in a separate list.
			if (auto GameInstance = (UObject*)GetWorld()->GetOwningGameInstance())
			{
				int ReferencedOffset = GameInstance->GetOffset("ReferencedObjects", false);

				if (ReferencedOffset != -1)
					GameInstance->Get<TArray<UObject*>>(ReferencedOffset).Add(Class);
			}

			if (bLostBefore)
			{
				LOG_WARN(LogBots, "FishBots: the Phoebe spawner data was freed even though we keep it; native bots made before this are unsafe.");
			}
			else
			{
				LOG_INFO(LogBots, "FishBots: loaded the Phoebe spawner data and keep it in memory.");
			}

			return Class;
		}

		// The spawner data components (SpawnParams, Skillset, Behavior, GameplayAbility, Inventory, Cosmetic...).
		inline std::vector<UObject*> GetComponents(std::string& OutError, UObject** OutList = nullptr)
		{
			std::vector<UObject*> Components;
			auto SpawnerDataClass = GetSpawnerDataClass();

			if (!SpawnerDataClass)
			{
				OutError = "could not load BP_AISpawnerData_Phoebe";
				return Components;
			}

			auto SpawnerDataBase = FindScriptClass("FortAthenaAISpawnerData");
			auto CreatePath = FindAIFnPath("FortAthenaAISpawnerData.CreateComponentListFromClass");

			if (!SpawnerDataBase || CreatePath.empty())
			{
				OutError = "this build has no FortAthenaAISpawnerData.CreateComponentListFromClass";
				return Components;
			}

			FnCall Create(CreatePath);
			Create.Reset().Set<UObject*>("AISpawnerDataClass", SpawnerDataClass).Set<UObject*>("OuterObject", GetWorld());
			Create.Call(SpawnerDataBase->CreateDefaultObject());
			auto List = Create.Get<UObject*>("ReturnValue", nullptr);

			if (!List)
			{
				OutError = "CreateComponentListFromClass returned nothing";
				return Components;
			}

			if (OutList)
				*OutList = List;

			auto GetListPath = FindAIFnPath("FortAthenaAISpawnerDataComponentList.GetList");

			if (GetListPath.empty())
			{
				OutError = "this build has no FortAthenaAISpawnerDataComponentList.GetList";
				return Components;
			}

			FnCall GetList(GetListPath);
			GetList.Reset().Call(List);
			auto Array = GetList.Get<TArray<UObject*>>("ReturnValue");

			for (int i = 0; i < Array.Num(); ++i)
			{
				if (auto Component = Array.at(i))
					Components.push_back(Component);
			}

			// The returned array was allocated by the engine; it is left alone (a few bytes per bot) rather than freed
			// with the wrong allocator.

			if (Components.empty())
				OutError = "the Phoebe component list is empty";

			return Components;
		}

		inline UObject* FindComponent(const std::vector<UObject*>& Components, const std::string& Kind)
		{
			for (auto Component : Components)
			{
				if (ClassNameHas(Component, Kind))
					return Component;
			}

			return nullptr;
		}

		// Calls a no-parameter UFUNCTION that returns an object or class.
		inline UObject* CallGetter(UObject* Object, const std::string& ClassAndFn)
		{
			auto Path = FindAIFnPath(ClassAndFn);

			if (Path.empty() || !Object)
				return nullptr;

			FnCall Call(Path);
			Call.Reset().Call(Object);
			return Call.Get<UObject*>("ReturnValue", nullptr);
		}

		struct FNativeSetup
		{
			std::vector<UObject*> Components;
			UClass* ControllerClass = nullptr;
			UClass* PawnClass = nullptr;
			UObject* BehaviorTree = nullptr;

			// Object array slots of the components, then the two classes and the tree. The game doesn't know we hold
			// these, so a GC can free them at any time.
			std::vector<int> Indices;

			std::vector<UObject*> All() const
			{
				auto Objects = Components;
				Objects.push_back(ControllerClass);
				Objects.push_back(PawnClass);
				Objects.push_back(BehaviorTree);
				return Objects;
			}

			void Remember()
			{
				Indices.clear();

				for (auto Object : All())
					Indices.push_back(Object ? Object->InternalIndex : -1);
			}

			bool IsStillLive() const
			{
				auto Objects = All();

				if (Components.empty() || Indices.size() != Objects.size())
					return false;

				for (size_t i = 0; i < Objects.size(); ++i)
				{
					if (!IsLive(Objects[i], Indices[i]))
						return false;
				}

				return true;
			}
		};

		// Reused between bots, and built again when the world changes or a GC freed any part of it. Call PrepareSetup
		// before every use of Setup; never read it straight from an earlier tick.
		inline FNativeSetup Setup;
		inline UObject* SetupWorld = nullptr;

		inline bool PrepareSetup(std::string& OutError)
		{
			if (SetupWorld == GetWorld() && Setup.IsStillLive())
				return true;

			Setup = FNativeSetup{};
			Setup.Components = GetComponents(OutError);

			if (Setup.Components.empty())
				return false;

			std::string Names;

			for (auto Component : Setup.Components)
				Names += (Names.empty() ? "" : ", ") + Component->ClassPrivate->GetName();

			LOG_INFO(LogBots, "FishBots: Phoebe spawner data components: {}.", Names);

			if (auto SpawnParams = FindComponent(Setup.Components, "SpawnParams"))
			{
				Setup.ControllerClass = (UClass*)CallGetter(SpawnParams, "FortAthenaAISpawnerDataComponent_SpawnParamsBase.GetAIControllerClass");
				Setup.PawnClass = (UClass*)CallGetter(SpawnParams, "FortAthenaAISpawnerDataComponent_SpawnParamsBase.GetPawnClass");
			}

			if (!Setup.ControllerClass)
				Setup.ControllerClass = LoadBlueprintClass(L"/Game/Athena/AI/Phoebe/BP_PhoebePlayerController.BP_PhoebePlayerController_C");

			if (!Setup.PawnClass)
				Setup.PawnClass = LoadBlueprintClass(L"/Game/Athena/AI/Phoebe/BP_PlayerPawn_Athena_Phoebe.BP_PlayerPawn_Athena_Phoebe_C");

			if (auto Behavior = FindComponent(Setup.Components, "Behavior"))
				Setup.BehaviorTree = CallGetter(Behavior, "FortAthenaAISpawnerDataComponent_BehaviorBase.GetBehaviorTree");

			if (!Setup.BehaviorTree)
			{
				static auto BehaviorTreeClass = FindObject<UClass>(L"/Script/AIModule.BehaviorTree");
				Setup.BehaviorTree = LoadObject<UObject>(L"/Game/Athena/AI/Phoebe/BehaviorTrees/BT_Phoebe.BT_Phoebe", BehaviorTreeClass);
			}

			LOG_INFO(LogBots, "FishBots: native bot classes: controller {}, pawn {}, behaviour tree {}.",
				Setup.ControllerClass ? Setup.ControllerClass->GetName() : "none",
				Setup.PawnClass ? Setup.PawnClass->GetName() : "none",
				Setup.BehaviorTree ? Setup.BehaviorTree->GetName() : "none");

			if (!Setup.ControllerClass || !Setup.PawnClass || !Setup.BehaviorTree)
			{
				OutError = "missing the native controller, pawn or behaviour tree";
				Setup = FNativeSetup{};
				return false;
			}

			Setup.Remember();
			SetupWorld = GetWorld();
			return true;
		}

		// The class to respawn a native bot with. All bot pawns are gone during the bus ride, so a GC can free it.
		inline UClass* GetLivePawnClass(Bot* B)
		{
			if (IsLive(B->PawnClass, B->PawnClassIndex))
				return B->PawnClass;

			std::string Error;
			B->PawnClass = PrepareSetup(Error) ? Setup.PawnClass : nullptr;
			B->PawnClassIndex = B->PawnClass ? B->PawnClass->InternalIndex : -1;
			return B->PawnClass;
		}

		// Skill sets: the controller gets the list of skill set classes before it possesses the pawn, and digests them
		// itself into its Cache*SkillSet pointers. (Writing those pointers by hand put plain skill sets where digested
		// ones belong, and the perception update crashed reading them.)
		inline UObject* PendingSkillsetComponent = nullptr;
		inline int LastSkillSetCount = 0;

		inline void SetSkillSetsBeforePossess(AController* Controller)
		{
			LastSkillSetCount = 0;
			auto Path = FindAIFnPath("FortAthenaAISpawnerDataComponent_SkillsetBase.GetSkillSets");

			if (Path.empty() || !PendingSkillsetComponent || !Controller)
				return;

			FnCall GetSkillSets(Path);
			GetSkillSets.Reset().Call(PendingSkillsetComponent);
			auto SkillSets = GetSkillSets.Get<TArray<UObject*>>("ReturnValue");

			static int ClassesOffset = Controller->GetOffset("BotSkillSetClasses", false);

			if (ClassesOffset != -1)
			{
				Controller->Get<TArray<UObject*>>(ClassesOffset) = SkillSets; // The controller owns the array now.
				LastSkillSetCount = SkillSets.Num();
			}
		}

		// The digested skill sets the controller's updates read every frame. Running the behaviour tree without them
		// crashes the server (perception update), so a bot missing any of them stays one of ours.
		inline std::string MissingDigestedSkillSets(AController* Controller)
		{
			static const char* Names[] = { "CachePerceptionDigestedSkillSet", "CacheAimingDigestedSkillSet", "CacheMovementSkillSet" };
			std::string Missing;

			for (auto Name : Names)
			{
				int Offset = Controller->GetOffset(Name, false);

				if (Offset != -1 && !Controller->Get<UObject*>(Offset))
					Missing += (Missing.empty() ? "" : ", ") + std::string(Name);
			}

			return Missing;
		}

		inline void ApplyAbilities(Bot* B, UObject* AbilityComponent)
		{
			if (!AbilityComponent || !B->PlayerState)
				return;

			auto AbilitySystemComponent = B->PlayerState->GetAbilitySystemComponent();

			if (!AbilitySystemComponent)
				return;

			static int SetsOffset = AbilityComponent->GetOffset("InitialGameplayAbilitiesSet", false);

			if (SetsOffset == -1)
				return;

			auto& Sets = AbilityComponent->Get<TArray<UFortAbilitySet*>>(SetsOffset);
			auto PlayerSet = GetPlayerAbilitySet(); // SpawnBot already gave this one.

			for (int i = 0; i < Sets.Num(); ++i)
			{
				if (auto Set = Sets.at(i); Set && Set != PlayerSet)
					Set->GiveToAbilitySystem(AbilitySystemComponent);
			}
		}

		inline void ApplyItems(Bot* B, UObject* InventoryComponent)
		{
			if (!InventoryComponent || !B->Inventory)
				return;

			static int ItemsOffset = InventoryComponent->GetOffset("Items", false);

			if (ItemsOffset == -1)
				return;

			auto& Items = InventoryComponent->Get<TArray<FItemAndCount>>(ItemsOffset);

			for (int i = 0; i < Items.Num(); ++i)
			{
				auto& Entry = Items.at(i, FItemAndCount::GetStructSize());

				if (Entry.GetItem() && Entry.GetCount() > 0)
					B->Inventory->AddItem(Entry.GetItem(), nullptr, Entry.GetCount());
			}

			B->Inventory->Update();
		}

		// Starts (or restarts, after a new pawn) the behaviour tree. RunBehaviorTree sets up the blackboard too.
		inline bool StartBehaviorTree(Bot* B)
		{
			std::string Error;

			if (!B->Controller || !PrepareSetup(Error) || !MissingDigestedSkillSets(B->Controller).empty())
				return false;

			static int TreeOffset = B->Controller->GetOffset("BehaviorTree", false);

			if (TreeOffset != -1)
				B->Controller->Get<UObject*>(TreeOffset) = Setup.BehaviorTree;

			static FnCall Run("/Script/AIModule.AIController.RunBehaviorTree");

			if (!Run.IsValid())
				return false;

			Run.Reset().Set<UObject*>("BTAsset", Setup.BehaviorTree).Call(B->Controller);
			bool bStarted = Run.Get<bool>("ReturnValue", false);

			if (bStarted)
			{
				static auto Started = FindAIFnPath("FortAthenaAIBotController.BlueprintOnBehaviorTreeStarted");

				if (!Started.empty())
				{
					FnCall Call(Started);
					Call.Reset().Call(B->Controller);
				}
			}

			B->NativeStartTime = Now();
			B->NativeStartLocation = B->Pawn ? B->Pawn->GetActorLocation() : FVector();
			B->bNativeChecked = false;
			return bStarted;
		}

		inline void StopBehaviorTree(Bot* B)
		{
			static int BrainOffset = B->Controller ? B->Controller->GetOffset("BrainComponent", false) : -1;

			if (BrainOffset == -1 || !B->Controller)
				return;

			if (auto BrainComponent = B->Controller->Get<UObject*>(BrainOffset))
			{
				static FnCall Stop("/Script/AIModule.BrainComponent.StopLogic");
				FString Reason(L"FishBots fallback");
				Stop.Reset().Set("Reason", Reason).Call(BrainComponent);
			}
		}

		inline void OnPawnPossessed(Bot* B)
		{
			B->bTreePaused = false;

			if (!StartBehaviorTree(B))
			{
				B->bNative = false; // Our brain drives it from here.
				LOG_WARN(LogBots, "FishBots: could not restart the behaviour tree for {}; it is one of ours now.", B->PlayerState ? B->PlayerState->GetPlayerName().ToString() : "a bot");
			}
		}

		// Our brain takes the bot back (the native AI did nothing on this build).
		inline void Release(Bot* B)
		{
			StopBehaviorTree(B);
			B->bNative = false;
			B->bTreePaused = false;
			B->bHasMoveTarget = false;
			B->NextThinkTime = 0.f;
		}

		// After landing, a native bot that hasn't moved in 25s means the behaviour tree isn't driving it (no navmesh on
		// the server, a missing service...). When every native bot is like that, hand them all back to our brain.
		inline int IdleChecks = 0;
		inline int MovingChecks = 0;

		inline void Watch(Bot* B, float Time)
		{
			if (B->bNativeChecked || B->NativeStartTime < 0.f || !B->Pawn || Time - B->NativeStartTime < 25.f)
				return;

			B->bNativeChecked = true;
			double Moved = Dist2D(B->Pawn->GetActorLocation(), B->NativeStartLocation);

			if (Moved > 500)
			{
				if (MovingChecks++ == 0)
					LOG_INFO(LogBots, "FishBots: Fortnite's own bot AI is moving bots ({} moved {:.0f} in 25s).", B->PlayerState->GetPlayerName().ToString(), Moved);

				return;
			}

			IdleChecks++;
			LOG_WARN(LogBots, "FishBots: native bot {} moved only {:.0f} in 25s after its behaviour tree started.", B->PlayerState->GetPlayerName().ToString(), Moved);

			if (MovingChecks == 0 && IdleChecks >= 5)
			{
				Fail("native bots stood still for 25s after landing");
				bGaveUp = true;

				for (auto Other : AllBots)
				{
					if (Other->bNative)
						Release(Other);
				}

				LOG_WARN(LogBots, "FishBots: handed every native bot back to our own brain.");
			}
		}

		// Decides who drives a native bot on the ground right now. Fortnite's AI picks weapons from slots that nothing
		// fills on a client build, so it can't arm itself or shoot: our brain takes over to find a weapon, to fight and to
		// get out of the storm, and the behaviour tree does the rest. Returns true while the tree is driving.
		inline bool Drive(Bot* B, float Time, bool bThink)
		{
			if (bThink)
			{
				FVector Center;
				float Radius = 0.f;
				bool bInStorm = GetSafeZone(Center, Radius) && Dist2D(B->Pawn->GetActorLocation(), Center) > Radius;
				bool bLookForWeapon = !B->bHasWeapon && Time - B->LandedTime < 90.f;
				bool bFight = B->bHasWeapon && (B->State == EBotState::Fighting || Brain::FindTarget(B, Time));
				const char* Why = bFight ? "fight" : bLookForWeapon ? "find a weapon" : bInStorm ? "leave the storm" : Brain::IsHealing(B) ? "heal"
					: Time < B->PaceUntil ? "stop pacing" : B->SmashActor ? "break what's in its way" : Time < B->WalkOffUntil ? "get unstuck" : B->bBouncing ? "use a bounce plant or launch pad" : nullptr;
				static int Logged = 0;

				if (Why)
					B->KeepBrainUntil = Time + 6.f;

				if (Why && !B->bTreePaused)
				{
					// Our brain goes on the way it was going, or it turns back every time the two swap.
					if (auto Velocity = Native::GetVelocityPtr(B->Pawn); Velocity && std::abs((double)Velocity->X) + std::abs((double)Velocity->Y) > 100)
						B->Heading = (float)LookAt(FVector(0, 0, 0), FVector(Velocity->X, Velocity->Y, 0)).Yaw;

					StopBehaviorTree(B);

					static FnCall StopMovement("/Script/Engine.Controller.StopMovement");
					StopMovement.Reset().Call(B->Controller);

					B->bTreePaused = true;
					B->bHasMoveTarget = B->bHasMoveTarget && Time < B->PaceUntil; // That goal was just picked for it.

					if (Logged++ < 40)
						LOG_INFO(LogBots, "FishBots: our brain takes {} to {}.", B->PlayerState->GetPlayerName().ToString(), Why);
				}
				else if (!Why && B->bTreePaused && Time >= B->KeepBrainUntil)
				{
					StopFiring(B);
					Nav::GiveViewBack(B);
					B->bTreePaused = false;

					if (!StartBehaviorTree(B))
					{
						LOG_WARN(LogBots, "FishBots: {}'s behaviour tree didn't start again; it is one of ours now.", B->PlayerState->GetPlayerName().ToString());
						B->bNative = false;
						return false;
					}

					if (Logged++ < 40)
						LOG_INFO(LogBots, "FishBots: Fortnite's own AI drives {} again.", B->PlayerState->GetPlayerName().ToString());
				}
			}

			if (B->bTreePaused)
				return false;

			if (bThink)
			{
				CollectNearbyPickups(B);
				Watch(B, Time);
			}

			return B->bNative; // Watch can hand the bots back.
		}

		// The game's own AI spawner (AthenaAISystem.AISpawner.RequestSpawn) builds the bot the way Epic does,
		// including the digested skill sets that a hand-built controller never gets. It spawns a few frames later, so
		// the requests are kept here and the new bots are taken over by TickPending.
		struct FPendingRequest
		{
			int RequestID = -1;
			float Time = 0.f;
			FVector Location;
		};

		inline std::vector<FPendingRequest> Pending;
		inline bool bSpawnerFailed = false;
		inline int Adopted = 0;
		inline bool bSpawnerWorks = false; // A requested bot showed up at least once this session.

		inline UObject* GetAISpawner()
		{
			auto World = GetWorld();

			if (!World)
				return nullptr;

			static int AISystemOffset = World->GetOffset("AISystem", false);
			UObject* AISystem = AISystemOffset != -1 ? World->Get<UObject*>(AISystemOffset) : nullptr;

			if (AISystem)
			{
				int SpawnerOffset = AISystem->GetOffset("AISpawner", false);

				if (SpawnerOffset != -1)
				{
					if (auto Spawner = AISystem->Get<UObject*>(SpawnerOffset))
						return Spawner;
				}
			}

			// Builds without the AISpawner property: any live AthenaAISpawner (not the class default).
			if (auto SpawnerClass = FindScriptClass("AthenaAISpawner"))
			{
				for (auto Object : GetAllObjectsOfClass(SpawnerClass))
				{
					if (Object && !Object->GetName().starts_with("Default__"))
						return Object;
				}
			}

			return nullptr;
		}

		inline bool RequestFromGameSpawner(const FVector& Location, std::string& OutError)
		{
			// TickPending recognises the new bots by the controller class found here.
			if (!PrepareSetup(OutError))
				return false;

			auto Spawner = GetAISpawner();

			if (!Spawner)
			{
				OutError = "the world has no AthenaAISystem.AISpawner";
				return false;
			}

			auto RequestPath = FindAIFnPath("AthenaAISpawner.RequestSpawn");

			if (RequestPath.empty())
			{
				OutError = "this build has no AthenaAISpawner.RequestSpawn";
				return false;
			}

			UObject* List = nullptr;
			GetComponents(OutError, &List); // A fresh component list per request; the spawner keeps it.

			if (!List)
				return false;

			FTransform SpawnTransform{};
			SpawnTransform.Translation = Location;
			SpawnTransform.Scale3D = FVector(1, 1, 1);

			FnCall Request(RequestPath);
			Request.Reset().Set<UObject*>("AISpawnerComponentList", List).Set<FTransform>("SpawnTransform", SpawnTransform).Set<bool>("bUrgentRequest", true);
			Request.Call(Spawner);
			int RequestID = Request.Get<int>("ReturnValue", -1);

			if (RequestID < 0)
			{
				OutError = std::format("RequestSpawn refused the request ({})", RequestID);
				return false;
			}

			Pending.push_back({ RequestID, Now(), Location });

			if (Pending.size() == 1 && Adopted == 0)
				LOG_INFO(LogBots, "FishBots: asked the game's AI spawner for a bot (request {}).", RequestID);

			return true;
		}

		inline bool IsKnownController(AActor* Controller)
		{
			for (auto B : AllBots)
			{
				if (B->Controller == Controller)
					return true;
			}

			return false;
		}

		inline bool HasPending() { return !Pending.empty(); }

		// So a request we replaced with one of our bots can't still produce an uncounted bot later.
		inline void CancelRequest(int RequestID)
		{
			auto Path = FindAIFnPath("AthenaAISpawner.CancelRequest");
			auto Spawner = GetAISpawner();

			if (Path.empty() || !Spawner)
				return;

			FnCall Cancel(Path);
			Cancel.Reset().Set<int>("RequestID", RequestID).Call(Spawner);
		}

		// Takes over the bots the game's spawner made, and gives up on it if nothing shows up.
		inline void TickPending()
		{
			if (Pending.empty())
				return;

			std::string SetupError;
			TArray<AActor*> Controllers;

			if (PrepareSetup(SetupError))
				Controllers = UGameplayStatics::GetAllActorsOfClass(GetWorld(), Setup.ControllerClass);

			int NoPawn = 0, NoPlayerState = 0;

			for (int i = 0; i < Controllers.Num() && !Pending.empty(); ++i)
			{
				auto Controller = (AController*)Controllers.at(i);

				if (!Controller || Controller->IsActorBeingDestroyed() || IsKnownController(Controller))
					continue;

				Ids::Give(Controller->GetPlayerState()); // Even without a pawn yet: before the player state is first sent.

				auto Pawn = (AFortPlayerPawnAthena*)Controller->GetPawn();

				// Not finished spawning yet.
				if (!Pawn) { NoPawn++; continue; }
				if (!Controller->GetPlayerState()) { NoPlayerState++; continue; }

				auto Request = Pending.front();
				Pending.erase(Pending.begin());

				auto B = AdoptBot(Controller, Pawn, Pawn->GetActorLocation(), Pawn->ClassPrivate, true);

				if (!B)
					continue;

				B->bNative = true;
				B->NativeStartTime = Now();
				B->NativeStartLocation = Pawn->GetActorLocation();
				bSpawnerWorks = true;

				if (Adopted++ == 0)
				{
					auto Missing = MissingDigestedSkillSets(Controller);
					LOG_INFO(LogBots, "FishBots: the game's AI spawner made {} ({:.1f}s after the request); digested skill sets: {}.",
						B->PlayerState->GetPlayerName().ToString(), Now() - Request.Time, Missing.empty() ? std::string("all there") : "missing " + Missing);
				}
			}

			Controllers.Free();

			// Nothing after 10s: spawn ours for that request instead (the spawner may be at its AI limit). If it never
			// made a single bot, it doesn't work on this server, so replace every open request.
			if (!Pending.empty() && Now() - Pending.front().Time > 10.f)
			{
				if (!bSpawnerWorks)
				{
					LastError = std::format("the game's AI spawner made no bot within 10s (new controllers without a pawn: {}, without a player state: {})", NoPawn, NoPlayerState);
					bGaveUp = true;
					LOG_WARN(LogBots, "FishBots: Fortnite's own bot AI: {}; using our bots for this session.", LastError);
				}

				int Replaced = 0;

				while (!Pending.empty() && (!bSpawnerWorks || Now() - Pending.front().Time > 10.f))
				{
					auto Request = Pending.front();
					Pending.erase(Pending.begin());
					CancelRequest(Request.RequestID);
					SpawnBot(Request.Location);
					Replaced++;
				}

				LOG_WARN(LogBots, "FishBots: replaced {} request(s) the game's AI spawner didn't fill with our own bots ({} native bots so far).", Replaced, Adopted);
			}
		}

		inline Bot* SpawnNativeBot(const FVector& Location)
		{
			std::string Error;

			if (!PrepareSetup(Error))
			{
				Fail(Error);
				return nullptr;
			}

			auto GameState = Cast<AFortGameStateAthena>(GetWorld()->GetGameState());
			int PlayersLeftBefore = GameState ? GameState->GetPlayersLeft() : -1;

			PendingSkillsetComponent = FindComponent(Setup.Components, "Skillset");
			auto B = SpawnBot(Location, Setup.ControllerClass, Setup.PawnClass, SetSkillSetsBeforePossess);
			PendingSkillsetComponent = nullptr;

			if (!B)
			{
				Fail("SpawnBot failed with the native classes");
				return nullptr;
			}

			int SkillSets = LastSkillSetCount;
			ApplyAbilities(B, FindComponent(Setup.Components, "GameplayAbility"));
			ApplyItems(B, FindComponent(Setup.Components, "Inventory"));

			if (auto Missing = MissingDigestedSkillSets(B->Controller); !Missing.empty())
			{
				// The bot exists already; keep it, driven by our brain.
				Fail(std::format("the controller has no {} after possessing ({} skill sets given)", Missing, SkillSets));
				return B;
			}

			B->bNative = true;

			if (!StartBehaviorTree(B))
			{
				// The bot exists already; keep it, driven by our brain.
				B->bNative = false;
				Fail("RunBehaviorTree(BT_Phoebe) failed");
				return B;
			}

			if (Spawned++ == 0)
			{
				LOG_INFO(LogBots, "FishBots: first native bot {} ({} skill sets, behaviour tree running; players left {} -> {}).",
					B->PlayerState->GetPlayerName().ToString(), SkillSets, PlayersLeftBefore, GameState ? GameState->GetPlayersLeft() : -1);
			}

			return B;
		}

		inline void Reset()
		{
			Setup = FNativeSetup{};
			SetupWorld = nullptr;
			Spawned = 0;
			Pending.clear();
			Adopted = 0;
			bSpawnerWorks = false;
			bSpawnerFailed = false;
			IdleChecks = 0;
			MovingChecks = 0;
		}
	}

	inline bool SpawnAnyBot(const FVector& Location)
	{
		if (NativeAI::IsActive())
		{
			// The game's own spawner first. The hand-built native bot is the old way: on 26.30 its controller never
			// gets digested skill sets, so it ends up one of ours.
			if (!NativeAI::bSpawnerFailed)
			{
				std::string Error;

				if (NativeAI::RequestFromGameSpawner(Location, Error))
					return true; // NativeAI::TickPending takes it over once it exists.

				NativeAI::bSpawnerFailed = true;
				LOG_WARN(LogBots, "FishBots: the game's AI spawner can't be used ({}); building native bots by hand.", Error);
			}

			if (NativeAI::SpawnNativeBot(Location))
				return true;
		}

		return SpawnBot(Location) != nullptr;
	}
}
