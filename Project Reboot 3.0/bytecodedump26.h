#pragma once

// 26.x diagnostics: writes a blueprint class's functions (raw script bytes, with every object, property and name they
// refer to) to %TEMP%\FishMP\bytecode\<class>.txt, so a blueprint that misbehaves on the server can be read without
// its paks. Each class is written once per run. Only used with bLogClientRPCs.

#include "reboot.h"
#include "UObjectArray.h"
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace BytecodeDump26
{
	using FPointerNames = std::unordered_map<uint64, std::string>;

	inline void NameToString(const FName* Name, std::string* Out)
	{
		*Out = Name->ToString();
	}

	// The script scan can mistake other bytes for a name. Nothing with a destructor may live in this frame.
	inline bool TryNameToString(const FName* Name, std::string* Out)
	{
		__try
		{
			NameToString(Name, Out);
			return true;
		}
		__except (1)
		{
			return false;
		}
	}

	inline void AddProperties(UStruct* Struct, FPointerNames& Names)
	{
		auto StructName = ((UObject*)Struct)->GetName();

		for (void* Property = *(void**)(__int64(Struct) + Offsets::Children); Property; Property = GetNext(Property))
			Names.emplace((uint64)Property, std::format("{}.{}@0x{:x}", StructName, GetFNameOfProp(Property)->ToString(), *(int*)(__int64(Property) + Offsets::Offset_Internal)));
	}

	// UStruct::Children (the functions) sits just before ChildProperties, and UField::Next follows UObject.
	inline std::vector<UObject*> GetFunctions(UStruct* Class)
	{
		std::vector<UObject*> Functions;

		for (auto Function = *(UObject**)(__int64(Class) + Offsets::Children - 8); Function && Functions.size() < 1000; Function = *(UObject**)(__int64(Function) + 0x28))
			Functions.push_back(Function);

		return Functions;
	}

	inline void DumpFunction(std::ofstream& Out, UObject* Function, const std::unordered_map<uint64, UObject*>& Objects, const FPointerNames& Properties)
	{
		auto& Script = *(TArray<uint8>*)(__int64(Function) + Offsets::Script);
		Out << "\nFUNCTION " << Function->GetName() << " (" << Script.Num() << " bytes)\n";

		for (void* Property = *(void**)(__int64(Function) + Offsets::Children); Property; Property = GetNext(Property))
			Out << "  local/param " << GetFNameOfProp(Property)->ToString() << std::format(" @0x{:x}\n", *(int*)(__int64(Property) + Offsets::Offset_Internal));

		if (Script.Num() <= 0 || Script.Num() > 0x100000 || !Script.Data)
			return;

		auto Bytes = (uint8*)Script.Data;

		for (int i = 0; i < Script.Num(); i += 32)
		{
			Out << std::format("  {:05x}:", i);

			for (int k = i; k < i + 32 && k < Script.Num(); ++k)
				Out << std::format(" {:02x}", Bytes[k]);

			Out << "\n";
		}

		for (int i = 0; i + 8 <= Script.Num(); ++i)
		{
			uint64 Value;
			memcpy(&Value, Bytes + i, sizeof(Value));

			if (auto It = Properties.find(Value); It != Properties.end())
				Out << std::format("  ref {:05x} property {}\n", i, It->second);
			else if (auto Object = Objects.find(Value); Object != Objects.end())
				Out << std::format("  ref {:05x} object {}\n", i, Object->second->GetFullName());

			// EX_VirtualFunction, EX_NameConst and EX_LocalVirtualFunction are followed by an FScriptName: comparison
			// index, display index (the same in a shipping build), number.
			if ((Bytes[i] == 0x1B || Bytes[i] == 0x21 || Bytes[i] == 0x45) && i + 13 <= Script.Num())
			{
				int Index[3];
				memcpy(Index, Bytes + i + 1, sizeof(Index));

				if (Index[0] > 0 && Index[0] == Index[1] && Index[2] >= 0 && Index[2] < 100000)
				{
					FName Name{};
					memcpy(&Name, &Index[0], 4);
					memcpy((uint8*)&Name + 4, &Index[2], 4);
					std::string Text;

					if (TryNameToString(&Name, &Text))
						Out << std::format("  ref {:05x} name {}\n", i + 1, Text);
				}
			}
		}
	}

	// Instance: an object of the class, for its property values.
	// Each takes about 0.1 s of the game's time, and dozens in a row froze a match for seconds: only with -dumpscripts.
	inline void DumpClass(UObject* Instance, bool bAlways = false)
	{
		static bool bOn = std::string(GetCommandLineA()).find("-dumpscripts") != std::string::npos;

		if (!bOn && !bAlways)
			return;

		static std::set<UObject*> Dumped;
		static auto StructClass = FindObject<UClass>(L"/Script/CoreUObject.Struct");
		static auto ScriptStructClass = FindObject<UClass>(L"/Script/CoreUObject.ScriptStruct");

		if (!Instance || !Instance->ClassPrivate || !StructClass || !ScriptStructClass || !ChunkedObjects || !Dumped.insert((UObject*)Instance->ClassPrivate).second)
			return;

		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		auto Folder = std::filesystem::path(Temp) / L"FishMP" / L"bytecode";
		std::error_code Error;
		std::filesystem::create_directories(Folder, Error);
		auto File = Folder / (((UObject*)Instance->ClassPrivate)->GetName() + ".txt");
		std::ofstream Out(File);

		if (!Out)
		{
			LOG_WARN(LogDev, "Bytecode: could not write {}.", File.string());
			return;
		}

		auto Started = GetTickCount64();
		std::unordered_map<uint64, UObject*> Objects;
		FPointerNames Properties;
		Objects.reserve(ChunkedObjects->Num());

		for (int i = 0; i < ChunkedObjects->Num(); ++i)
		{
			auto Object = ChunkedObjects->GetObjectByIndex(i);

			if (!Object)
				continue;

			Objects.emplace((uint64)Object, Object);

			if (Object->ClassPrivate == ScriptStructClass)
				AddProperties((UStruct*)Object, Properties);
		}

		for (UStruct* Class = Instance->ClassPrivate; Class; Class = Class->GetSuperStruct())
		{
			AddProperties(Class, Properties);

			for (auto Function : GetFunctions(Class))
				AddProperties((UStruct*)Function, Properties);
		}

		for (UStruct* Class = Instance->ClassPrivate; Class; Class = Class->GetSuperStruct())
		{
			auto FullName = ((UObject*)Class)->GetFullName();
			Out << "\n==== " << FullName << "\n";

			for (void* Property = *(void**)(__int64(Class) + Offsets::Children); Property; Property = GetNext(Property))
			{
				int Offset = *(int*)(__int64(Property) + Offsets::Offset_Internal);
				uint64 Value = 0;

				if (Offset >= 0 && Offset + 8 <= Instance->ClassPrivate->GetPropertiesSize())
					memcpy(&Value, (uint8*)Instance + Offset, sizeof(Value));

				auto Object = Objects.find(Value);
				Out << std::format("  {} @0x{:x} = {:016x} {}\n", GetFNameOfProp(Property)->ToString(), Offset, Value, Object != Objects.end() ? Object->second->GetFullName() : std::string());
			}

			if (FullName.find("/Script/") != std::string::npos) // native: no bytecode
				continue;

			for (auto Function : GetFunctions(Class))
				DumpFunction(Out, Function, Objects, Properties);
		}

		LOG_INFO(LogDev, "Bytecode: wrote {} in {} ms.", File.string(), GetTickCount64() - Started);
	}
}
