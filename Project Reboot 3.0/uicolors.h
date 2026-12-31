#pragma once

// A player's game on every build: gives Fortnite's own menus and HUD the launcher's colours. Blue surfaces become the launcher's dark
// teal, equally bright, and yellow buttons become its amber. Pictures (textures) keep their colours. Off with -fishcolors=off.
//
// Everything is found by name in the game's own class descriptions, so there are no addresses to look up for a new build. The colours
// are changed where widgets and materials are described (what each new widget copies), not where the game sets one while it runs:
// rarities, teams, health and the like are mostly set that way and must keep their meaning. The rest of those is told by its name.

#include "selftest.h"
#include "Class.h"
#include "Object.h"
#include "UObjectArray.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace UIColors
{
	struct FColor { float R, G, B, A; };

	// ---- From the game's colours to the launcher's ----------------------------------------------------------------

	inline float ToScreen(float V) { return V <= 0.0031308f ? V * 12.92f : 1.055f * std::pow(V, 1 / 2.4f) - 0.055f; }
	inline float ToLinear(float V) { return V <= 0.04045f ? V / 12.92f : std::pow((V + 0.055f) / 1.055f, 2.4f); }
	inline float Brightness(const FColor& C) { return 0.299f * C.R + 0.587f * C.G + 0.114f * C.B; }

	// Returns false when the colour stays. The result of a change is a colour that stays the same when it's changed again.
	inline bool Map(FColor& Color)
	{
		float Most = (std::max)({ Color.R, Color.G, Color.B });

		if (!std::isfinite(Color.R + Color.G + Color.B) || (std::min)({ Color.R, Color.G, Color.B }) < 0 || Most < 0.001f || Most > 100)
			return false;

		float Glow = (std::max)(1.f, Most);
		FColor C = { ToScreen(Color.R / Glow), ToScreen(Color.G / Glow), ToScreen(Color.B / Glow), 1 };
		float High = (std::max)({ C.R, C.G, C.B }), Low = (std::min)({ C.R, C.G, C.B }), Range = High - Low;

		if (Range < 0.03f || Range / High < 0.12f) // white, grey and black
			return false;

		float Hue = 60 * (High == C.R ? std::fmod((C.G - C.B) / Range + 6, 6.f) : High == C.G ? (C.B - C.R) / Range + 2 : (C.R - C.G) / Range + 4);
		FColor New;

		if (Hue >= 180 && Hue <= 262)
		{
			// theme.dart in the launcher, the dark look: background, surface, field, line, quiet, text.
			static const FColor Ramp[] = { { 0, 0, 0 }, { 6, 20, 27 }, { 13, 34, 44 }, { 21, 48, 60 }, { 39, 73, 90 }, { 157, 183, 193 }, { 239, 247, 248 }, { 255, 255, 255 } };
			float Wanted = Brightness(C) * 255;
			int i = 1;

			while (i < 7 && Brightness(Ramp[i]) < Wanted)
				++i;

			auto& A = Ramp[i - 1], &B = Ramp[i];
			float Part = std::clamp((Wanted - Brightness(A)) / (Brightness(B) - Brightness(A)), 0.f, 1.f);
			New = { (A.R + (B.R - A.R) * Part) / 255, (A.G + (B.G - A.G) * Part) / 255, (A.B + (B.B - A.B) * Part) / 255, 1 };
		}
		else if (Hue >= 43 && Hue <= 68 && Range / High > 0.45f)
		{
			New = { High, High * 185 / 255, High * 46 / 255, 1 }; // the accent, FFB92E
		}
		else
			return false;

		FColor Result = { ToLinear(New.R) * Glow, ToLinear(New.G) * Glow, ToLinear(New.B) * Glow, Color.A };

		if (std::abs(Result.R - Color.R) + std::abs(Result.G - Color.G) + std::abs(Result.B - Color.B) < 0.002f * Glow)
			return false;

		Color = Result;
		return true;
	}

	// Colours that tell the player something.
	inline bool HasMeaning(std::string Name)
	{
		static const char* Words[] = { "rarity", "health", "shield", "storm", "safezone", "team", "squad", "damage", "siphon", "stamina", "energy", "cosmetic",
			"banner", "series", "reticle", "crosshair", "colorblind", "minimap", "marker", "playercolor", "playerindex" };

		for (auto& C : Name)
			C = (char)std::tolower((unsigned char)C);

		return std::any_of(std::begin(Words), std::end(Words), [&](const char* Word) { return Name.find(Word) != std::string::npos; });
	}

	// ---- Reading the game's descriptions ----------------------------------------------------------------------------

	inline bool Read(const void* From, void* To, size_t Size)
	{
		__try { memcpy(To, From, Size); return true; }
		__except (1) { return false; }
	}

	inline std::string PathOf(UObject* Object)
	{
		std::string Path;

		for (int i = 0; Object && i < 16; ++i, Object = Object->OuterPrivate)
			Path = Object->GetName() + (Path.empty() ? "" : ".") + Path;

		return Path;
	}

	inline std::string KindOf(void* Property)
	{
		static std::unordered_map<void*, std::string> Known;
		static bool bObjects = Fortnite_Version < 12.10; // properties were objects before
		auto Class = *(void**)(__int64(Property) + (bObjects ? 0x10 : 8));
		auto [Found, bNew] = Known.try_emplace(Class);

		if (bNew && Class)
			Found->second = bObjects ? ((UObject*)Class)->GetName() : ((FName*)Class)->ToString();

		return Found->second;
	}

	// A struct's kind is an object, a little after the property's own offset. The same place for all of them.
	inline UStruct* StructOf(void* Property)
	{
		static auto StructClass = FindObject<UClass>(L"/Script/CoreUObject.ScriptStruct");
		static int Place = -1;

		for (int At = Place != -1 ? Place : (int)Offsets::Offset_Internal + 4; At <= (Place != -1 ? Place : (int)Offsets::Offset_Internal + 0x50); At += 4)
		{
			UObject* Object = nullptr;
			void* Class = nullptr;

			if (At % 8 || !Read((uint8*)Property + At, &Object, 8) || (uint64)Object < 0x10000 || (uint64)Object % 8)
				continue;

			if (!Read((uint8*)Object + offsetof(UObject, ClassPrivate), &Class, 8) || !Class || Class != StructClass && !SelfTest::IsLive(Object))
				continue;

			if (Class != StructClass && !Object->IsA(StructClass))
				continue;

			Place = At;
			return (UStruct*)Object;
		}

		return nullptr;
	}

	struct FPlace
	{
		int Offset;
		int Root; // of the property on the object itself
		std::string RootName, Name;
	};

	inline void AddColors(std::vector<FPlace>& Places, UStruct* Struct, int Start, int Root, const std::string& RootName, const std::string& Prefix, int Depth)
	{
		for (; Struct; Struct = Struct->GetSuperStruct())
		{
			for (auto Property = *(void**)(__int64(Struct) + Offsets::Children); Property; Property = GetNext(Property))
			{
				if (KindOf(Property) != "StructProperty")
					continue;

				auto Inner = StructOf(Property);

				if (!Inner)
					continue;

				auto Name = GetFNameOfProp(Property)->ToString();
				int Own = *(int*)(__int64(Property) + Offsets::Offset_Internal), Offset = Start + Own;

				if (Inner->GetName() == "LinearColor")
					Places.push_back({ Offset, Depth ? Root : Own, Depth ? RootName : Name, Prefix + Name });
				else if (Depth < 5)
					AddColors(Places, Inner, Offset, Depth ? Root : Own, Depth ? RootName : Name, Prefix + Name + ".", Depth + 1);
			}
		}
	}

	enum class EWhat { Nothing, Material, Widget, Style };

	struct FClassInfo
	{
		int Index = -1; // another class can come to the same address
		EWhat What = EWhat::Nothing;
		bool bDynamic = false, bRead = false;
		std::vector<FPlace> Places;
	};

	inline FClassInfo& InfoOf(UClass* Class)
	{
		static std::unordered_map<UClass*, FClassInfo> Known;
		auto& Info = Known[Class];

		if (Info.Index == Class->InternalIndex)
			return Info;

		Info = {};
		Info.Index = Class->InternalIndex;

		for (UStruct* Struct = Class; Struct && Info.What == EWhat::Nothing; Struct = Struct->GetSuperStruct())
		{
			auto Name = Struct->GetName();

			if (Name == "MaterialInstanceDynamic")
				Info.bDynamic = true;
			else if (Name == "MaterialInstance")
				Info.What = EWhat::Material;
			else if (Name == "Widget")
				Info.What = EWhat::Widget;
			else if (Name == "CommonButtonStyle" || Name == "CommonTextStyle" || Name == "CommonBorderStyle" || Name == "SlateWidgetStyleContainerBase" || Name == "SlateBrushAsset")
				Info.What = EWhat::Style;
		}

		return Info;
	}

	// ---- Changing ------------------------------------------------------------------------------------------------------

	inline int ChangedMaterials = 0, ChangedPlaces = 0, ChangedLive = 0, Faults = 0;
	inline bool bStopped = false;

	// Every change with its colours, in Developer mode (-log), to see what a build has.
	inline void Note(const std::string& Path, const std::string& Name, const FColor& Old, const FColor& New)
	{
		static const bool bOn = (std::string(GetCommandLineA()) + " ").find(" -log ") != std::string::npos;
		static std::ofstream File;
		static int Lines = 0;

		if (!bOn || Lines++ >= 30000)
			return;

		if (Lines == 1)
		{
			wchar_t Temp[MAX_PATH]{};
			GetTempPathW(MAX_PATH, Temp);
			File.open(std::wstring(Temp) + L"FishMP\\uicolors-" + std::format(L"{:.2f}", Fortnite_Version) + L".txt");
		}

		File << std::format("{} | {} | {:.3f} {:.3f} {:.3f} | {:.3f} {:.3f} {:.3f}\n", Path, Name, Old.R, Old.G, Old.B, New.R, New.G, New.B);
	}

	inline uint64 Mix(uint64 A, uint64 B) { return (A ^ (B + 0x9E3779B97F4A7C15 + (A << 6) + (A >> 2))) * 0xFF51AFD7ED558CCD; }

	// Is it drawn on the screen itself, not in the world? The number of that kind differs between builds.
	inline bool IsScreenMaterial(UObject* Base)
	{
		static auto Domains = FindObject<UEnum>(L"/Script/Engine.EMaterialDomain");
		static int Screen = Domains ? (int)Domains->GetValue("MD_UI") : -1;
		static int Offset = Base->GetOffset("MaterialDomain", false);
		static bool bSaid = false;

		if (!bSaid)
		{
			bSaid = true;
			LOG_INFO(LogInit, "[Colours] Materials for the screen are kind {} (at 0x{:x}).", Screen, Offset);
		}

		return Screen != -1 && Offset != -1 && Base->Get<uint8>(Offset) == Screen;
	}

	// The colours a material has by itself have no list to read. But their names are known from the instances that set them, so ask
	// every instance for those too.
	struct FBase
	{
		int Index = -1; // another object can come to the same address
		std::unordered_set<uint64> Names;
		std::vector<std::pair<UObject*, int>> Instances;
	};

	inline std::unordered_map<UObject*, FBase> Bases;

	inline FBase& BaseOf(UObject* Base)
	{
		auto& Known = Bases[Base];

		if (Known.Index != Base->InternalIndex)
		{
			Known = {};
			Known.Index = Base->InternalIndex;
		}

		return Known;
	}

	inline bool GetColor(UObject* Material, uint64 Name, FColor& Color)
	{
		static const char* Path = "/Script/Engine.MaterialInstanceDynamic.K2_GetVectorParameterValue";
		static auto GetFn = FindObject<UFunction>(L"/Script/Engine.MaterialInstanceDynamic.K2_GetVectorParameterValue");
		static int Offset = GetFn ? FindOffsetStruct(Path, "ReturnValue", false) : -1;
		static int NameSize = AreNamesFourBytes() ? 4 : 8;

		if (Offset <= 0)
			return false;

		std::vector<uint8> Params(((UStruct*)GetFn)->GetPropertiesSize() + 32, 0);
		memcpy(Params.data(), &Name, NameSize);
		Material->ProcessEvent(GetFn, Params.data());
		memcpy(&Color, Params.data() + Offset, sizeof(Color));
		return true;
	}

	inline std::vector<std::pair<UObject*, int>> Again; // instances to look at once more, for a name that was new

	inline void ChangeMaterial(UObject* Material, bool bDynamic)
	{
		static auto MaterialClass = FindObject<UClass>(L"/Script/Engine.Material");
		static auto InstanceClass = FindObject<UClass>(L"/Script/Engine.MaterialInstance");
		static auto ValueStruct = FindObject<UStruct>(L"/Script/Engine.VectorParameterValue");
		static auto SetFn = FindObject<UFunction>(L"/Script/Engine.MaterialInstanceDynamic.SetVectorParameterValue");
		static int ParentOffset = Material->GetOffset("Parent", false), ValuesOffset = Material->GetOffset("VectorParameterValues", false);
		static int ColorOffset = ValueStruct ? FindOffsetStruct("/Script/Engine.VectorParameterValue", "ParameterValue", false) : -1;
		static int ToOffset = SetFn ? FindOffsetStruct("/Script/Engine.MaterialInstanceDynamic.SetVectorParameterValue", "Value", false) : -1;
		static int Size = ValueStruct ? ValueStruct->GetPropertiesSize() + 3 & ~3 : 0;
		static int NameSize = AreNamesFourBytes() ? 4 : 8;
		static bool bLayers = ValueStruct && FindObject(L"/Script/Engine.MaterialParameterInfo"); // which layer it's for comes after the name
		static std::unordered_set<uint64> Changed;

		if (!MaterialClass || !InstanceClass || ParentOffset == -1 || ValuesOffset == -1 || ColorOffset <= 0 || ToOffset <= 0 || Size < ColorOffset + 16)
			return;

		std::vector<UObject*> Chain;
		UObject* Base = Material;

		for (; Base && Base->IsA(InstanceClass) && Chain.size() < 16; Base = Base->Get<UObject*>(ParentOffset))
			Chain.push_back(Base);

		if (!Base || !Base->IsA(MaterialClass) || !IsScreenMaterial(Base))
			return;

		struct FChange { uint64 Name; FColor Old, New; };
		std::vector<FChange> Changes;
		std::unordered_set<uint64> Seen;
		auto& Known = BaseOf(Base);
		bool bNewName = false;

		for (auto Current : Chain)
		{
			auto& Values = Current->Get<TArray<uint8>>(ValuesOffset); // only its start and length are used

			if (Values.Num() <= 0 || Values.Num() > 500 || !Values.Data)
				continue;

			for (int i = 0; i < Values.Num(); ++i)
			{
				auto Value = Values.Data + i * Size;
				uint64 Name = 0;
				memcpy(&Name, Value, NameSize);

				if (bLayers && Value[NameSize] != 2 || !Seen.insert(Name).second)
					continue;

				bNewName |= Known.Names.insert(Name).second;

				// The game itself set this one while running: a rarity, a team's colour...
				if (Current == Material && bDynamic)
					continue;

				FColor Old = *(FColor*)(Value + ColorOffset), New = Old;

				// One that has been drawn before doesn't follow its parent's changes by itself.
				if (Map(New) || Current != Material && Changed.contains(Mix((uint64)Current, Name)))
					Changes.push_back({ Name, Old, New });
			}
		}

		for (auto Name : Known.Names)
		{
			FColor Old{};

			if (Seen.contains(Name) || !GetColor(Material, Name, Old))
				continue;

			if (FColor New = Old; Map(New))
				Changes.push_back({ Name, Old, New });
		}

		if (bNewName)
		{
			Again.insert(Again.end(), Known.Instances.begin(), Known.Instances.end());
			Known.Instances.clear();
		}

		Known.Instances.push_back({ Material, Material->InternalIndex });

		if (Changes.empty())
			return;

		for (size_t i = 0; i < Chain.size(); ++i)
		{
			if (HasMeaning(PathOf(Chain[i])))
				return;
		}

		auto Path = PathOf(Material);
		int Done = 0;

		for (auto& Change : Changes)
		{
			FName Name;
			memcpy(&Name, &Change.Name, sizeof(Name));
			auto Text = Name.ToString();

			if (HasMeaning(Text))
				continue;

			// This function only uses what every material instance has, and also tells the renderer.
			std::vector<uint8> Params(((UStruct*)SetFn)->GetPropertiesSize() + 32, 0);
			memcpy(Params.data(), &Change.Name, NameSize);
			memcpy(Params.data() + ToOffset, &Change.New, sizeof(FColor));
			Material->ProcessEvent(SetFn, Params.data());
			Changed.insert(Mix((uint64)Material, Change.Name));
			++Done;

			if (!bDynamic)
				Note(Path, Text, Change.Old, Change.New);
		}

		ChangedMaterials += Done > 0;
	}

	inline void ChangePlaces(UObject* Object, FClassInfo& Info)
	{
		static std::unordered_set<uint64> Changed; // name of the widget, place, old colour

		if (!Info.bRead)
		{
			Info.bRead = true;
			AddColors(Info.Places, Object->ClassPrivate, 0, 0, "", "", 0);
			std::erase_if(Info.Places, [](const FPlace& Place) { return HasMeaning(Place.Name); });
		}

		if (Info.Places.empty())
			return;

		// Is it a description that others are copied from, or one that's already in use?
		bool bLive = true;

		for (auto Outer = Object; Outer && bLive; Outer = Outer->OuterPrivate)
			bLive = !(Outer->ObjectFlags & 0x30) && !Outer->ClassPrivate->GetName().ends_with("Class"); // a default object or archetype

		uint64 OwnName = Object->NamePrivate.ComparisonIndex.Value, ClassName = ((UObject*)Object->ClassPrivate)->NamePrivate.ComparisonIndex.Value;
		bool bDefault = Object->ObjectFlags & 0x10;
		std::string Path;

		for (auto& Place : Info.Places)
		{
			auto& Color = Object->Get<FColor>(Place.Offset);
			FColor Old = Color, New = Old;

			if (!Map(New))
				continue;

			auto KeyOf = [&](uint64 Name) { return Mix(Mix(Mix(Name, Place.Offset), *(uint64*)&Old.R), *(uint32*)&Old.B); };

			if (bLive)
			{
				// Only what it still has from its description. The game set the others.
				if (!Changed.contains(KeyOf(OwnName)) && !Changed.contains(KeyOf(ClassName)))
					continue;

				auto SetFn = Place.RootName == "ColorAndOpacity" || Place.RootName == "BrushColor" || Place.RootName == "FillColorAndOpacity" ? Object->FindFunction("Set" + Place.RootName) : nullptr;

				if (SetFn)
				{
					int Size = ((UStruct*)SetFn)->GetPropertiesSize();
					std::vector<uint8> Params(Size + 64, 0);
					memcpy(Params.data(), (uint8*)Object + Place.Root, Size);
					*(FColor*)(Params.data() + Place.Offset - Place.Root) = New;
					Object->ProcessEvent(SetFn, Params.data());
				}

				Color = New;
				++ChangedLive;
				continue;
			}

			if (Path.empty())
				Path = PathOf(Object);

			if (HasMeaning(Path))
				return;

			Changed.insert(KeyOf(bDefault ? ClassName : OwnName));
			Color = New;
			++ChangedPlaces;
			Note(Path, Place.Name, Old, New);
		}
	}

	// Returns false if the object isn't loaded yet.
	inline bool Look(UObject* Object)
	{
		// Not made or loaded completely yet
		if (Object->ObjectFlags & (0x200 | 0x400 | 0x1000 | 0x2000))
			return false;

		if (Object->ObjectFlags & (0x8000 | 0x10000) || !Object->ClassPrivate) // being deleted
			return true;

		auto& Info = InfoOf(Object->ClassPrivate);

		if (Info.What == EWhat::Material)
			ChangeMaterial(Object, Info.bDynamic);
		else if (Info.What != EWhat::Nothing)
			ChangePlaces(Object, Info);

		return true;
	}

	inline bool LookGuarded(UObject* Object)
	{
		__try { return Look(Object); }
		__except (1) { ++Faults; return true; }
	}

	// In Developer mode, once: which picture or material each widget in use draws and the material's colours, to find what's left.
	inline void ListUsed()
	{
		static int ResourceOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "ResourceObject", false);
		static auto InstanceClass = FindObject<UClass>(L"/Script/Engine.MaterialInstance");
		static int ParentOffset = -1;
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		std::ofstream File(std::wstring(Temp) + L"FishMP\\uicolors-used-" + std::format(L"{:.2f}", Fortnite_Version) + L".txt");
		int Count = ChunkedObjects ? ChunkedObjects->Num() : UnchunkedObjects->Num();
		static const std::string Tint = "TintColor.SpecifiedColor";

		for (int i = 0; ResourceOffset > 0 && i < Count; ++i)
		{
			auto Object = GetObjectByIndex(i);

			if (!Object || Object->ObjectFlags & (0x10 | 0x20 | 0x200 | 0x400 | 0x1000 | 0x2000 | 0x8000 | 0x10000) || !Object->ClassPrivate)
				continue;

			auto& Info = InfoOf(Object->ClassPrivate);

			if (Info.What != EWhat::Widget || !Info.bRead)
				continue;

			for (auto& Place : Info.Places)
			{
				static int TintOffset = FindOffsetStruct("/Script/SlateCore.SlateBrush", "TintColor", false);

				if (!Place.Name.ends_with(Tint))
					continue;

				auto Resource = Object->Get<UObject*>(Place.Offset - TintOffset + ResourceOffset);

				if (!SelfTest::IsLive(Resource))
					continue;

				auto& Color = Object->Get<FColor>(Place.Offset);
				File << std::format("{} | {} | {:.3f} {:.3f} {:.3f} {:.2f} | {} {}", PathOf(Object), Place.Name, Color.R, Color.G, Color.B, Color.A, Resource->ClassPrivate->GetName(), PathOf(Resource));

				if (InstanceClass && Resource->IsA(InstanceClass))
				{
					if (ParentOffset == -1)
						ParentOffset = Resource->GetOffset("Parent", false);

					auto Base = Resource;

					for (int Up = 0; Up < 16 && Base && Base->IsA(InstanceClass); ++Up)
						Base = Base->Get<UObject*>(ParentOffset);

					if (Base)
					{
						File << " of " << PathOf(Base);

						for (auto Id : BaseOf(Base).Names)
						{
							FColor Value{};
							FName Name;
							memcpy(&Name, &Id, sizeof(Name));

							if (GetColor(Resource, Id, Value))
								File << std::format("; {} {:.3f} {:.3f} {:.3f}", Name.ToString(), Value.R, Value.G, Value.B);
						}
					}
				}

				File << "\n";
			}
		}
	}

	inline void ListUsedGuarded()
	{
		__try { ListUsed(); }
		__except (1) { ++Faults; }
	}

	inline bool IsOn()
	{
		static const bool bOff = std::string(GetCommandLineA()).find("-fishcolors=off") != std::string::npos;
		return !bOff && !bStopped && (ChunkedObjects || UnchunkedObjects);
	}

	// Goes through the game's objects a little at a time. What was looked at before only costs one comparison.
	inline void Tick()
	{
		if (!IsOn())
			return;

		static std::vector<UObject*> Done;
		static int Next = 0, Rounds = 0;
		static LARGE_INTEGER Frequency{};

		if (!Frequency.QuadPart)
			QueryPerformanceFrequency(&Frequency);

		int Count = ChunkedObjects ? ChunkedObjects->Num() : UnchunkedObjects->Num();
		LARGE_INTEGER Start, Now;
		QueryPerformanceCounter(&Start);

		if ((int)Done.size() < Count)
			Done.resize(Count + 0x10000);

		if (Next >= Count)
			Next = 0;

		if (!Again.empty())
		{
			for (auto& [Object, Index] : Again)
			{
				if (Index < Count && GetObjectByIndex(Index) == Object)
					Done[Index] = nullptr;
			}

			Again.clear();
		}

		// A minute after the start, a lobby or a match is up.
		static const ULONGLONG ListAt = (std::string(GetCommandLineA()) + " ").find(" -log ") != std::string::npos ? GetTickCount64() + 60000 : 0;
		static bool bListed = false;

		if (ListAt && !bListed && GetTickCount64() >= ListAt)
		{
			bListed = true;
			ListUsedGuarded();
		}

		for (int i = 0; i < Count; ++i)
		{
			auto Item = GetItemByIndex(Next);
			auto Object = Item ? Item->Object : nullptr;

			if (Object != Done[Next] && (!Object || LookGuarded(Object)))
				Done[Next] = Object;

			if (++Next >= Count)
			{
				Next = 0;

				if (Rounds++ < 3 || Rounds % 600 == 0)
					LOG_INFO(LogInit, "[Colours] Round {}: {} objects, {} materials, {} colours in descriptions and {} in use changed.", Rounds, Count, ChangedMaterials, ChangedPlaces, ChangedLive);
			}

			if (i % 64 == 63)
			{
				QueryPerformanceCounter(&Now);

				if ((Now.QuadPart - Start.QuadPart) * 1000 >= 2 * Frequency.QuadPart) // 2 ms
					break;
			}
		}

		if (Faults > 20)
		{
			bStopped = true;
			LOG_WARN(LogInit, "[Colours] Stopped, reading the game's objects failed {} times.", Faults);
		}
	}
}
