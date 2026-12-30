#pragma once

#include "FortItem.h"
#include "Object.h"
#include "Class.h"

#include "SoftObjectPath.h"
#include "SoftObjectPtr.h"
#include "Texture2D.h"

#include "reboot.h"

class UFortItemDefinition : public UObject
{
public:
	UFortItem* CreateTemporaryItemInstanceBP(int Count, int Level = 1); // Should Level be 20?
	float GetMaxStackSize();

	// 30.00 moved many item settings into a list of components on the item. Returns the settings of the one with this name, or null.
	uint8* GetComponentData(const std::string& StructName);

	// 30.00: how the item behaves as a pickup. Older versions have these settings on the item itself.
	bool ReadPickupFlag(const std::string& Name, bool bDefault);
	uint8 ReadPickupByte(const std::string& Name, uint8 Default);

	// Pickaxes, building pieces and the edit tool stay with their player.
	bool LooksDroppable();

	bool DoesAllowMultipleStacks()
	{
		static auto bAllowMultipleStacksOffset = GetOffset("bAllowMultipleStacks");
		static auto bAllowMultipleStacksFieldMask = GetFieldMask(GetProperty("bAllowMultipleStacks"));
		return ReadBitfieldValue(bAllowMultipleStacksOffset, bAllowMultipleStacksFieldMask);
	}

	FSoftObjectPath& GetDisplayAssetPath()
	{
		static auto DisplayAssetPathOffset = GetOffset("DisplayAssetPath");
		return Get<FSoftObjectPath>(DisplayAssetPathOffset);
	}

	TSoftObjectPtr<UTexture2D>& GetLargePreviewImage()
	{
		static auto LargePreviewImageOffset = GetOffset("LargePreviewImage");
		return Get<TSoftObjectPtr<UTexture2D>>(LargePreviewImageOffset);
	}

	static UClass* StaticClass()
	{
		static auto Class = FindObject<UClass>(L"/Script/FortniteGame.FortItemDefinition");
		return Class;
	}
};

struct FItemAndCount
{
private:
	int                                                Count;                                                    // 0x0000(0x0004) (Edit, BlueprintVisible, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
	unsigned char                                      UnknownData00[0x4];                                       // 0x0004(0x0004) MISSED OFFSET
	UFortItemDefinition* Item;                                                     // 0x0008(0x0008) (Edit, BlueprintVisible, ZeroConstructor, IsPlainOldData, NoDestructor, HasGetValueTypeHash, NativeAccessSpecifierPublic)
public:
	int& GetCount()
	{
		return Count;
	}

	UFortItemDefinition*& GetItem()
	{
		return Item;
	}


	static UStruct* GetStruct()
	{
		static auto Struct = FindObject<UStruct>(L"/Script/FortniteGame.ItemAndCount");
		return Struct;
	}

	static int GetStructSize() { return GetStruct()->GetPropertiesSize(); }
};