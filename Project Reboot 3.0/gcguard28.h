#pragma once

// 28.00: the server crashed in the game's garbage collection, which followed a reference to something that was already deleted (the
// address wasn't even mapped anymore). The crash happens on another thread and doesn't say whose reference it was. This looks at the
// references of everything in the level right before the collection starts, says whose is stale, and clears it.
// Only references the class describes as properties can be checked, also those in lists and structs, but not those in maps and sets.
// Log lines start with "GC guard:". (-nogcguard turns it off.)

#include "reboot.h"
#include "animals26.h"
#include "fishbots.h"
#include "hooking.h"
#include "npcs26.h"
#include "oldbuilds.h"
#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace GCGuard28
{
	enum class EPlace { Object, ObjectList, StructList };

	struct FLayout;

	struct FReference
	{
		int Offset;
		EPlace Place;
		std::string Name;
		FLayout* Struct = nullptr; // of a StructList
	};

	struct FLayout
	{
		std::vector<FReference> References;
		int Size = 0; // from one struct to the next in a list
		int Index = -1; // of the class, because another one can come to the same address
		FLayout* Super = nullptr;
	};

	inline std::unordered_map<UStruct*, std::unique_ptr<FLayout>> Layouts;

	// Whether a reference leads to an object that's still there.
	inline bool IsStale(UObject* Object)
	{
		if (!Object)
			return false;

		int Index = -1;

		if ((uint64)Object < 0x10000 || (uint64)Object > 0x7FFFFFFFFFFF || (uint64)Object % 8 || !Animals26::Read((uint8*)Object + 0xC, &Index, sizeof(Index)))
			return true;

		return Index < 0 || Index >= ChunkedObjects->Num() || GetObjectByIndex(Index) != Object;
	}

	// These two are found by what they look like, a little after the property's own offset: a list's kind of element belongs to
	// the list, and a struct's kind is an object.
	inline void* FindElement(void* List)
	{
		for (int At = (int)Offsets::Offset_Internal + 4; At < (int)Offsets::Offset_Internal + 0x50; At += 4)
		{
			void* Element = nullptr, *Owner = nullptr;

			if (((uint64)List + At) % 8 || !Animals26::Read((uint8*)List + At, &Element, 8) || (uint64)Element < 0x10000 || (uint64)Element % 8)
				continue;

			if (Animals26::Read((uint8*)Element + 0x10, &Owner, 8) && Owner == List)
				return Element;
		}

		return nullptr;
	}

	inline UStruct* FindStruct(void* Property)
	{
		static auto StructClass = FindObject<UClass>(L"/Script/CoreUObject.ScriptStruct");

		for (int At = (int)Offsets::Offset_Internal + 4; At < (int)Offsets::Offset_Internal + 0x50; At += 4)
		{
			uint64 Value = 0;

			if (((uint64)Property + At) % 8 || !Animals26::Read((uint8*)Property + At, &Value, 8))
				continue;

			if (auto Object = Npcs26::AsObject(Value); Object && StructClass && Object->IsA(StructClass))
				return (UStruct*)Object;
		}

		return nullptr;
	}

	inline FLayout* GetLayout(UStruct* Struct);

	enum class EKind { Other, Object, Interface, List, Struct };

	inline EKind GetKind(void* Property)
	{
		static std::unordered_map<void*, EKind> Known;
		auto [Found, bNew] = Known.try_emplace(*(void**)(__int64(Property) + 8), EKind::Other);

		if (bNew)
		{
			auto Name = OldBuilds::KindOf(Property);
			Found->second = Name == "ObjectProperty" || Name == "ClassProperty" || Name == "ObjectPtrProperty" || Name == "ClassPtrProperty" ? EKind::Object
				: Name == "InterfaceProperty" ? EKind::Interface : Name == "ArrayProperty" ? EKind::List : Name == "StructProperty" ? EKind::Struct : EKind::Other;
		}

		return Found->second;
	}

	// Those of one class, without its parents' (they have their own layout). Structs in it are taken whole.
	inline void AddReferences(FLayout& Layout, UStruct* Struct, int Start, const std::string& Prefix, int Depth)
	{
		for (auto Class = Struct; Class; Class = Depth > 0 ? Class->GetSuperStruct() : nullptr)
		{
			for (auto Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
			{
				auto Kind = GetKind(Property);

				if (Kind == EKind::Other)
					continue;

				auto Name = Prefix + GetFNameOfProp(Property)->ToString();
				int Offset = Start + *(int*)(__int64(Property) + Offsets::Offset_Internal);

				if (Kind == EKind::Object || Kind == EKind::Interface)
				{
					Layout.References.push_back({ Offset, EPlace::Object, Name });
				}
				else if (Kind == EKind::Struct)
				{
					if (auto Inner = Depth < 6 ? FindStruct(Property) : nullptr)
						AddReferences(Layout, Inner, Offset, Name + ".", Depth + 1);
				}
				else if (auto Element = FindElement(Property))
				{
					auto ElementKind = GetKind(Element);

					if (ElementKind == EKind::Object)
					{
						Layout.References.push_back({ Offset, EPlace::ObjectList, Name });
					}
					else if (auto Inner = ElementKind == EKind::Struct ? FindStruct(Element) : nullptr)
					{
						auto Of = GetLayout(Inner);

						if (Of->Size > 0)
							Layout.References.push_back({ Offset, EPlace::StructList, Name, Of });
					}
				}
			}
		}
	}

	inline FLayout* GetLayout(UStruct* Struct)
	{
		auto& Layout = Layouts[Struct];

		if (Layout && Layout->Index == Struct->InternalIndex)
			return Layout.get();

		// An older one stays in memory: lists of other classes can point to it.
		if (Layout)
			static_cast<void>(Layout.release());

		Layout = std::make_unique<FLayout>();
		auto Result = Layout.get(); // the map can move while the rest is read
		Result->Index = Struct->InternalIndex;
		int Alignment = *(int*)(__int64(Struct) + Offsets::PropertiesSize + 4);
		Result->Size = Struct->GetPropertiesSize();

		if (Alignment > 0 && Alignment <= 64 && !(Alignment & Alignment - 1))
			Result->Size = Result->Size + Alignment - 1 & ~(Alignment - 1);

		if (auto Super = Struct->GetSuperStruct())
			Result->Super = GetLayout(Super);

		AddReferences(*Result, Struct, 0, "", 0);
		return Result;
	}

	struct FScan
	{
		UObject* Object = nullptr; // whose references are looked at
		int Checked = 0, Stale = 0;
	};

	inline FScan Scan;

	inline void Clear(UObject** Place, const std::string& Name)
	{
		static FLogBudget Budget{ 60 };
		++Scan.Stale;

		if (Budget.Take())
		{
			auto Outer = Scan.Object->GetOuter();
			LOG_WARN(LogDev, "GC guard: {} ({}) of {} still has {} 0x{:x}, which is gone. Cleared it, the server would have crashed.", Scan.Object->GetName(),
				((UObject*)Scan.Object->ClassPrivate)->GetName(), Outer ? Outer->GetName() : "nothing", Name, (uint64)*Place);
		}

		*Place = nullptr;
	}

	// Lists of structs whose first reference can't be an address: the list's memory was freed and is somebody else's now.
	inline bool IsFreed(uint8* Data, int Num, int Size, int Offset)
	{
		for (int i = 0; i < Num; ++i)
		{
			uint64 Value = 0;

			if (!Animals26::Read(Data + (size_t)i * Size + Offset, &Value, 8) || Value && (Value < 0x10000 || Value > 0x7FFFFFFFFFFF || Value % 8))
				return true;
		}

		return false;
	}

	// Nothing may be written into such a list, so its owner loses it as a whole.
	inline void DropList(uint8* Place, const std::string& Name)
	{
		static FLogBudget Budget{ 60 };
		++Scan.Stale;

		if (Budget.Take())
		{
			auto Outer = Scan.Object->GetOuter();
			LOG_WARN(LogDev, "GC guard: {} ({}) of {} has a list {} of {} whose memory was freed. Dropped it, the server would have crashed.", Scan.Object->GetName(),
				((UObject*)Scan.Object->ClassPrivate)->GetName(), Outer ? Outer->GetName() : "nothing", Name, *(int*)(Place + 8));
		}

		*(uint8**)Place = nullptr;
		*(int*)(Place + 8) = *(int*)(Place + 12) = 0;
	}

	inline bool HasReferences(const FLayout* Layout)
	{
		for (; Layout; Layout = Layout->Super)
		{
			if (!Layout->References.empty())
				return true;
		}

		return false;
	}

	inline void Check(uint8* Base, const FLayout& Layout, const std::string& Prefix, int Depth)
	{
		if (Layout.Super)
			Check(Base, *Layout.Super, Prefix, Depth);

		for (auto& Reference : Layout.References)
		{
			auto Place = Base + Reference.Offset;

			if (Reference.Place == EPlace::Object)
			{
				++Scan.Checked;

				if (IsStale(*(UObject**)Place))
					Clear((UObject**)Place, Prefix + Reference.Name);

				continue;
			}

			auto Data = *(uint8**)Place;
			int Num = *(int*)(Place + 8), Max = *(int*)(Place + 12);

			if (!Data || Num <= 0 || Num > Max || Num > 20000)
				continue;

			int First = 0, Size = 8;

			if (Reference.Place == EPlace::StructList)
			{
				auto& Inner = Reference.Struct->References;
				auto Found = std::find_if(Inner.begin(), Inner.end(), [](const FReference& One) { return One.Place == EPlace::Object; });
				First = Found != Inner.end() ? Found->Offset : -1;
				Size = Reference.Struct->Size;
			}

			if (First != -1 && IsFreed(Data, Num, Size, First))
			{
				DropList(Place, Prefix + Reference.Name);
				continue;
			}

			for (int i = 0; i < Num; ++i)
			{
				if (Reference.Place == EPlace::ObjectList)
				{
					++Scan.Checked;

					if (IsStale(((UObject**)Data)[i]))
						Clear((UObject**)Data + i, std::format("{}{}[{}]", Prefix, Reference.Name, i));
				}
				else if (Depth < 4 && HasReferences(Reference.Struct))
				{
					Check(Data + (size_t)i * Reference.Struct->Size, *Reference.Struct, Prefix + Reference.Name + ".", Depth + 1);
				}
			}
		}
	}

	inline void Run()
	{
		static int Runs = 0;
		LARGE_INTEGER Frequency, Before, After;
		QueryPerformanceFrequency(&Frequency);
		QueryPerformanceCounter(&Before);
		Scan = {};
		auto World = GetWorld();
		int LevelOffset = World ? World->GetOffset("PersistentLevel", false) : -1; // the first collection comes before there is a world
		auto Level = LevelOffset != -1 ? World->Get<UObject*>(LevelOffset) : nullptr;

		if (!Level)
		{
			static bool bLogged = false;

			if (!bLogged)
				LOG_INFO(LogDev, "GC guard: there is no {} yet, so nothing was looked at.", World ? "level" : "world");

			bLogged = true;
			return;
		}

		constexpr int ClassDefaultObject = 0x10;
		int Objects = 0;

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = GetObjectByIndex(i);

			if (!Object || Object->ObjectFlags & ClassDefaultObject || !Object->ClassPrivate)
				continue;

			// Actors, what they are made of, and what that is made of.
			auto Outer = Object->OuterPrivate;

			for (int Up = 0; Up < 3 && Outer && Outer != Level; ++Up)
				Outer = Outer->OuterPrivate;

			if (Outer != Level)
				continue;

			Scan.Object = Object;
			++Objects;
			Check((uint8*)Object, *GetLayout((UStruct*)Object->ClassPrivate), "", 0);
		}

		QueryPerformanceCounter(&After);

		if (++Runs <= 6 || Runs % 10 == 0 || Scan.Stale)
			LOG_INFO(LogDev, "GC guard: looked at {} references of {} objects in {:.1f} ms, {} were stale.", Scan.Checked, Objects,
				(double)(After.QuadPart - Before.QuadPart) * 1000.0 / (double)Frequency.QuadPart, Scan.Stale);
	}

	inline void (__fastcall* ReachabilityOriginal)(void* State, bool bWithTimeLimit) = nullptr;

	inline void __fastcall ReachabilityHook(void* State, bool bWithTimeLimit)
	{
		static bool bFailed = false;
		void* Address = nullptr;

		// The game holds its lock here, so nothing is made or deleted meanwhile.
		if (!bFailed && !FishBots::RunGuarded([](void*) { Run(); }, nullptr, &Address))
		{
			bFailed = true;
			LOG_ERROR(LogDev, "GC guard: caught a crash at 0x{:x}, so it's off now.", __int64(Address) - __int64(GetModuleHandleW(0)));
		}

		ReachabilityOriginal(State, bWithTimeLimit);
	}

	inline void Install()
	{
		auto Addr = RvaOnBuild(28.00, 0x1EEE0DC); // FRealtimeGC::PerformReachabilityAnalysis
		static const uint8 Expected[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57 };

		if (!Addr || !ChunkedObjects || std::string(GetCommandLineA()).find("-nogcguard") != std::string::npos)
			return;

		if (memcmp((void*)Addr, Expected, sizeof(Expected)) || !Hooking::MinHook::Hook((PVOID)Addr, (PVOID)ReachabilityHook, (PVOID*)&ReachabilityOriginal, "PerformReachabilityAnalysis"))
			LOG_WARN(LogDev, "GC guard: can't hook the garbage collection.");
	}
}
