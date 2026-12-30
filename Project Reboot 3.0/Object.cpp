#include "Object.h"

#include <vector>

#include "addresses.h"

#include "Class.h"
#include "KismetSystemLibrary.h"
#include "UObjectArray.h"
#include "Package.h"
#include "finder.h"

bool AreNamesFourBytes()
{
	static auto PathStruct = FindObject<UStruct>(L"/Script/CoreUObject.TopLevelAssetPath");
	static bool bFour = PathStruct ? PathStruct->GetPropertiesSize() == 8 : Fortnite_Version > 22.199; // 22.x has no such struct yet, but has the small names
	return bFour;
}

// Up to 21.10 a path is one name, "/package/path.assetname", and its text starts right after that.
bool HasPathAssetName()
{
	static auto PathStruct = FindObject<UStruct>(L"/Script/CoreUObject.SoftObjectPath");
	static bool bHas = AreNamesFourBytes() || !PathStruct || PathStruct->GetPropertiesSize() >= 0x20;
	return bHas;
}

void* UObject::GetProperty(const std::string& ChildName, bool bWarnIfNotFound) const
{
	for (auto CurrentClass = ClassPrivate; CurrentClass; CurrentClass = *(UClass**)(__int64(CurrentClass) + Offsets::SuperStruct))
	{
		void* Property = *(void**)(__int64(CurrentClass) + Offsets::Children);

		if (Property)
		{
			// LOG_INFO(LogDev, "Reading prop name..");

			std::string PropName = GetFNameOfProp(Property)->ToString();

			// LOG_INFO(LogDev, "PropName: {}", PropName);

			if (PropertyNamesEqual(PropName, ChildName))
			{
				return Property;
			}

			while (Property)
			{
				if (PropertyNamesEqual(PropName, ChildName))
				{
					return Property;
				}

				Property = GetNext(Property);
				PropName = Property ? GetFNameOfProp(Property)->ToString() : "";
			}
		}
	}

	if (bWarnIfNotFound)
		LOG_WARN(LogFinder, "Unable to find0{}", ChildName);

	return nullptr;
}


void* UObject::GetPropertyFunc(const std::string& ChildName, bool bWarnIfNotFound)
{
	auto Func = (UFunction*)this;
	void* Property = *(void**)(__int64(Func) + Offsets::Children);

	if (Property)
	{
		// LOG_INFO(LogDev, "Reading prop name..");

		std::string PropName = GetFNameOfProp(Property)->ToString();

		// LOG_INFO(LogDev, "PropName: {}", PropName);

		if (PropertyNamesEqual(PropName, ChildName))
		{
			return Property;
		}

		while (Property)
		{
			if (PropertyNamesEqual(PropName, ChildName))
			{
				return Property;
			}

			Property = GetNext(Property);
			PropName = Property ? GetFNameOfProp(Property)->ToString() : "";
		}
	}

	if (bWarnIfNotFound)
		LOG_WARN(LogFinder, "Unable to find3{}", ChildName);

	return nullptr;
}

void* UObject::GetProperty(const std::string& ChildName, bool bWarnIfNotFound)
{
	for (auto CurrentClass = ClassPrivate; CurrentClass; CurrentClass = *(UClass**)(__int64(CurrentClass) + Offsets::SuperStruct))
	{
		void* Property = *(void**)(__int64(CurrentClass) + Offsets::Children);

		if (Property)
		{
			// LOG_INFO(LogDev, "Reading prop name..");

			std::string PropName = GetFNameOfProp(Property)->ToString();

			// LOG_INFO(LogDev, "PropName: {}", PropName);

			if (PropertyNamesEqual(PropName, ChildName))
			{
				return Property;
			}

			while (Property)
			{
				if (PropertyNamesEqual(PropName, ChildName))
				{
					return Property;
				}

				Property = GetNext(Property);
				PropName = Property ? GetFNameOfProp(Property)->ToString() : "";
			}
		}
	}

	if (bWarnIfNotFound)
		LOG_WARN(LogFinder, "Unable to find0{}", ChildName);

	return nullptr;
}

int UObject::GetOffset(const std::string& ChildName, bool bWarnIfNotFound)
{
	auto Property = GetProperty(ChildName, bWarnIfNotFound);

	if (!Property)
		return -1;

	return *(int*)(__int64(Property) + Offsets::Offset_Internal);
}

int UObject::GetOffset(const std::string& ChildName, bool bWarnIfNotFound) const
{
	auto Property = GetProperty(ChildName, bWarnIfNotFound);

	if (!Property)
		return -1;

	return  *(int*)(__int64(Property) + Offsets::Offset_Internal);
}

// 22.40 has the property (read from its exe), but looking it up by name failed there, so nothing listened and the first tick
// of the game mode crashed.
int UObject::GetNetDriverOffset()
{
	int Offset = GetOffset("NetDriver");

	if (Offset != -1 || !HasServerFixes())
		return Offset;

	std::string Names;

	for (auto Class = ClassPrivate; Class && Names.size() < 3000; Class = *(UClass**)(__int64(Class) + Offsets::SuperStruct))
	{
		Names += " | " + Class->GetName() + ":";

		for (auto Property = *(void**)(__int64(Class) + Offsets::Children); Property && Names.size() < 3000; Property = GetNext(Property))
			Names += " " + GetFNameOfProp(Property)->ToString();
	}

	static auto WorldClass = FindObject<UClass>(L"/Script/Engine.World");
	Offset = IsA(WorldClass) ? 0x38 : Fortnite_Version < 25 ? 0x298 : 0x2A0;
	LOG_WARN(LogFinder, "No NetDriver among the properties of {}, using 0x{:x}. They are{}", GetFullName(), Offset, Names);
	return Offset;
}

int UObject::GetOffsetFunc(const std::string& ChildName, bool bWarnIfNotFound)
{
	auto Property = GetPropertyFunc(ChildName, bWarnIfNotFound);

	if (!Property)
		return -1;

	return  *(int*)(__int64(Property) + Offsets::Offset_Internal);
}

void* UObject::GetInterfaceAddress(UClass* InterfaceClass)
{
	static void* (*GetInterfaceAddressOriginal)(UObject* a1, UClass* a2) = decltype(GetInterfaceAddressOriginal)(Addresses::GetInterfaceAddress);
	return GetInterfaceAddressOriginal ? GetInterfaceAddressOriginal(this, InterfaceClass) : nullptr;
}

bool UObject::ReadBitfieldValue(int Offset, uint8_t FieldMask)
{
	return ReadBitfield(this->GetPtr<PlaceholderBitfield>(Offset), FieldMask);
}

void UObject::SetBitfieldValue(int Offset, uint8_t FieldMask, bool NewValue)
{
	SetBitfield(this->GetPtr<PlaceholderBitfield>(Offset), FieldMask, NewValue);
}

std::string UObject::GetPathName() const
{
	auto Path = UKismetSystemLibrary::GetPathName(this);
	auto Str = Path.ToString();
	Path.Data.FreeEngine();

	return Str;
}

std::string UObject::GetFullName() const
{
	return ClassPrivate ? ClassPrivate->GetName() + " " + GetPathName() : "NoClassPrivate";
}

UPackage* UObject::GetOutermost() const
{
	UObject* Top = (UObject*)this;
	for (;;)
	{
		UObject* CurrentOuter = Top->GetOuter();
		if (!CurrentOuter)
		{
			return Cast<UPackage>(Top);
		}
		Top = CurrentOuter;
	}
}

bool UObject::IsA(UStruct* otherClass) const
{
	UStruct* super = ClassPrivate;

	while (super)
	{
		if (otherClass == super)
			return true;

		super = super->GetSuperStruct();
	}

	return false;
}

void UObject::WarnNoFunction() const
{
	static int Logged = 0;

	if (Logged++ < 50)
		LOG_WARN(LogDev, "Skipped a call on {}: this build has no such function.", GetName());
}

void UObject::ProcessEventWithEmptyParms(UFunction* Function) const
{
	int Size = Function->GetPropertiesSize();

	if (Size <= 0 || Size > 0xFFFF) // No parameters (or the size can't be read): nothing to pass.
		return ProcessEventOriginal(this, Function, nullptr);

	std::vector<uint8> Parms(Size, 0);
	ProcessEventOriginal(this, Function, Parms.data());
}

UFunction* UObject::FindFunction(const std::string& ShortFunctionName)
{
	// We could also loop through children.
	
	UStruct* super = ClassPrivate;

	while (super)
	{
		if (auto Func = FindObject<UFunction>(super->GetPathName() + "." + ShortFunctionName))
			return Func;

		super = super->GetSuperStruct();
	}

	return nullptr;
}

/* class UClass* UObject::StaticClass()
{
	static auto Class = FindObject<UClass>(L"/Script/CoreUObject.Object");
	return Class;
} */

void UObject::AddToRoot()
{
	auto Item = GetItemByIndex(InternalIndex);

	if (!Item)
	{
		LOG_INFO(LogDev, "Invalid item");
		return;
	}

	// 30.00 also keeps a list of rooted objects, and the garbage collector only looks at that list. Setting the flag alone doesn't add
	// the object, and the game's function skips objects that already have it, so the game has to do both.
	static auto SetRootFlags = (bool(*)(FUObjectItem*, int32))RvaOnBuild(30.00, 0x13E389C);

	if (SetRootFlags)
	{
		SetRootFlags(Item, int32(EInternalObjectFlags::RootSet));
		return;
	}

	Item->SetRootSet();
}

bool UObject::IsValidLowLevel()
{
	if (this == nullptr)
	{
		// UE_LOG(LogUObjectBase, Warning, TEXT("NULL object"));
		return false;
	}
	if (IsBadReadPtr(this, 8)) // needed? (milxnor)
	{
		return false;
	}
	if (!ClassPrivate)
	{
		// UE_LOG(LogUObjectBase, Warning, TEXT("Object is not registered"));
		return false;
	}
	return ChunkedObjects ? ChunkedObjects->IsValid(this) : UnchunkedObjects ? UnchunkedObjects->IsValid(this) : false;
}

FORCEINLINE bool UObject::IsPendingKill() const
{
	return ChunkedObjects ? ChunkedObjects->GetItemByIndex(InternalIndex)->IsPendingKill() : UnchunkedObjects ? UnchunkedObjects->GetItemByIndex(InternalIndex)->IsPendingKill() : false;
}