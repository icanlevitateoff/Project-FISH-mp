#pragma once

// 26.x: upgrade benches, vending machines and characters all work through a conversation menu. This writes down what such a menu
// is made of, once per kind of machine and only when somebody uses it, to be able to bring the real one back. Changes nothing.

#include "reboot.h"
#include "bytecodedump26.h"
#include "Actor.h"
#include "ActorComponent.h"
#include "KismetTextLibrary.h"
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Menu26
{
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

	// TextProperty, StructProperty and so on.
	inline std::string GetTypeOf(void* Property)
	{
		void* Type = nullptr;
		uint32 Value = 0;
		FName Name{};
		std::string Text;

		if (!Read((uint8*)Property + 8, &Type, sizeof(Type)) || !Type || !Read(Type, &Value, sizeof(Value)))
			return Text;

		Name.ComparisonIndex.Value = Value;
		BytecodeDump26::TryNameToString(&Name, &Text);
		return Text;
	}

	// The value of one field: its first bytes, and whatever they look like they are.
	inline std::string DescribeField(UObject* Object, void* Property, int ClassSize, const std::unordered_map<uint64, UObject*>& Objects)
	{
		auto Name = GetFNameOfProp(Property)->ToString();
		int Offset = *(int*)(__int64(Property) + Offsets::Offset_Internal);
		uint64 Values[4]{};

		if (Offset < 0 || Offset >= ClassSize)
			return Name + "\n";

		memcpy(Values, (uint8*)Object + Offset, (std::min)((int)sizeof(Values), ClassSize - Offset));
		auto Line = std::format("{} {} @0x{:x} = {:016x} {:016x} {:016x} {:016x}", GetTypeOf(Property), Name, Offset, Values[0], Values[1], Values[2], Values[3]);

		if (auto Found = Objects.find(Values[0]); Found != Objects.end())
			Line += " -> " + Found->second->GetFullName();

		auto Type = GetTypeOf(Property);

		auto AddName = [&](const uint32* From) {
			uint32 Value = 0;
			FName Text{};
			Read(From, &Value, sizeof(Value));
			Text.ComparisonIndex.Value = Value; // names are 4 bytes in this exe
			std::string String;

			if (Value && BytecodeDump26::TryNameToString(&Text, &String))
				Line += " \"" + String + "\"";
		};

		if (Type == "TextProperty" && Values[0] && Offset + 0x18 <= ClassSize)
			Line += " \"" + UKismetTextLibrary::Conv_TextToString(*(FText*)((uint8*)Object + Offset)).ToString() + "\"";
		else if (Name.find("Tags") != std::string::npos && Type == "StructProperty" && Values[0] && (int)Values[1] > 0 && (int)Values[1] < 32)
		{
			for (int i = 0; i < (int)Values[1]; ++i)
				AddName((uint32*)Values[0] + i);
		}
		else if (Name.find("Tag") != std::string::npos || Name.find("Name") != std::string::npos)
			AddName((uint32*)Values);

		return Line + "\n";
	}

	inline UObject* GetPart(AActor* Actor)
	{
		static auto PartClass = FindObject<UClass>(L"/Script/CommonConversationRuntime.ConversationParticipantComponent");
		return Actor && PartClass ? (UObject*)Actor->GetComponentByClass(PartClass) : nullptr;
	}

	// Keyword: a part of the conversation's name, such as VendingMachine.
	inline void Dump(AActor* Machine, const std::string& Keyword)
	{
		static std::set<UObject*> Done;

		if (!ChunkedObjects || !Done.insert((UObject*)Machine->ClassPrivate).second)
			return;

		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::filesystem::path(Temp) / L"FishMP" / L"menus";
		std::error_code Error;
		std::filesystem::create_directories(Folder, Error);
		auto File = Folder / (((UObject*)Machine->ClassPrivate)->GetName() + ".txt");
		std::ofstream Out(File);

		if (!Out)
			return;

		std::unordered_map<uint64, UObject*> Objects;
		std::vector<UObject*> Wanted{ (UObject*)Machine };
		std::set<UObject*> Menus;

		if (auto Part = GetPart(Machine))
			Wanted.push_back(Part);

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = (UObject*)ChunkedObjects->GetObjectByIndex(i);

			if (!Object)
				continue;

			Objects.emplace((uint64)Object, Object);

			static std::unordered_map<UObject*, bool> IsMenu; // by class
			auto [Found, bNew] = IsMenu.try_emplace((UObject*)Object->ClassPrivate);

			if (bNew && Object->ClassPrivate)
				Found->second = ((UObject*)Object->ClassPrivate)->GetName() == "ConversationDatabase";

			if (Found->second && Object->GetName().find(Keyword) != std::string::npos)
				Menus.insert(Object);
		}

		for (auto& [Address, Object] : Objects)
		{
			for (UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
			{
				if (!Menus.contains(Outer))
					continue;

				if (Wanted.size() < 300)
					Wanted.push_back(Object);

				break;
			}
		}

		for (auto Object : Wanted)
		{
			Out << "\n==== " << Object->GetFullName() << "\n";

			for (UStruct* Class = Object->ClassPrivate; Class; Class = Class->GetSuperStruct())
			{
				auto Name = ((UObject*)Class)->GetName();

				if (Name == "Actor" || Name == "ActorComponent" || Name == "Object")
					break;

				Out << "-- " << Name << "\n";

				for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
					Out << "  " << DescribeField(Object, Property, Object->ClassPrivate->GetPropertiesSize(), Objects);
			}
		}

		LOG_INFO(LogDev, "Menu: wrote {} ({} menus, {} objects).", File.string(), Menus.size(), Wanted.size());
	}
}
