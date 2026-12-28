#pragma once

#include "Class.h"
#include "NetSerialization.h"
#include "UObjectArray.h"

#include "reboot.h"

struct FGameplayAbilitySpecHandle
{
	int Handle;

	/* void GenerateNewHandle()
	{
		if (true)
		{
			Handle = rand();
		}
		else
		{
			static int GHandle = 1;
			Handle = ++GHandle;
		}
	} */
};

struct FGameplayAbilityActivationInfo // TODO Move
{
	static UStruct* GetStruct()
	{
		static auto Struct = FindObject<UStruct>("/Script/GameplayAbilities.GameplayAbilityActivationInfo");
		return Struct;
	}

	static int GetStructSize() { return GetStruct()->GetPropertiesSize(); }
};

struct FGameplayAbilitySpec : FFastArraySerializerItem
{
	static int GetStructSize()
	{
		static auto GameplayAbilitySpecStruct = FindObject<UClass>("/Script/GameplayAbilities.GameplayAbilitySpec");
		static auto StructSize = GameplayAbilitySpecStruct->GetPropertiesSize();
			// *(int*)(__int64(GameplayAbilitySpecStruct) + Offsets::PropertiesSize);
		// LOG_INFO(LogAbilities, "StructSize: {}", StructSize);
		return StructSize;
	}

	UObject*& GetAbility()
	{
		static auto AbilityOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Ability");
		return *(UObject**)(__int64(this) + AbilityOffset);
	}

	FGameplayAbilitySpecHandle& GetHandle()
	{
		static auto HandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Handle");
		return *(FGameplayAbilitySpecHandle*)(__int64(this) + HandleOffset);
	}

	FGameplayAbilityActivationInfo* GetActivationInfo()
	{
		static auto ActivationInfoOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActivationInfo");
		return (FGameplayAbilityActivationInfo*)(__int64(this) + ActivationInfoOffset);
	}
};

// UE5 keeps the source object as a weak pointer (object index and serial number). Writing a plain pointer there left every
// ability we gave without a source, on the server and the client. An emote's ability reads its emote from it.
static bool IsSpecSourceWeak()
{
	static bool bWeak = []() {
		auto Struct = FindObject<UStruct>("/Script/GameplayAbilities.GameplayAbilitySpec");
		auto Property = Struct && !ArePropertiesObjects() ? Struct->GetPropertyFunc("SourceObject", false) : nullptr;

		// An FField starts with its vtable and then its class, which starts with its name.
		return Property && (*(FName**)(__int64(Property) + 8))->ToString().find("Weak") != std::string::npos;
	}();

	return bWeak;
}

static UObject* GetSpecSource(void* Spec, int SourceObjectOffset)
{
	if (!IsSpecSourceWeak())
		return *(UObject**)(__int64(Spec) + SourceObjectOffset);

	auto Weak = (int32*)(__int64(Spec) + SourceObjectOffset);
	auto Item = Weak[0] > 0 && Weak[1] != 0 ? GetItemByIndex(Weak[0]) : nullptr;
	return Item && Item->SerialNumber == Weak[1] ? (UObject*)Item->Object : nullptr;
}

static void SetSpecSource(void* Spec, int SourceObjectOffset, UObject* SourceObject)
{
	if (!IsSpecSourceWeak())
	{
		*(UObject**)(__int64(Spec) + SourceObjectOffset) = SourceObject;
		return;
	}

	auto Weak = (int32*)(__int64(Spec) + SourceObjectOffset);
	auto Item = SourceObject ? GetItemByIndex(SourceObject->InternalIndex) : nullptr;

	if (!Item)
	{
		Weak[0] = Weak[1] = 0;
		return;
	}

	// The engine hands out serial numbers counting up from 1000 the first time an object is weakly referenced. An object
	// without one gets ours, far above those.
	static volatile long NextSerial = 1600000000;
	InterlockedCompareExchange((volatile long*)&Item->SerialNumber, InterlockedIncrement(&NextSerial), 0);
	Weak[0] = SourceObject->InternalIndex;
	Weak[1] = Item->SerialNumber;
}

static FGameplayAbilitySpec* MakeNewSpec(UClass* GameplayAbilityClass, UObject* SourceObject = nullptr, bool bAlreadyIsDefault = false)
{
	auto NewSpec = Alloc<FGameplayAbilitySpec>(FGameplayAbilitySpec::GetStructSize());

	if (!NewSpec)
		return nullptr;

	auto DefaultAbility = bAlreadyIsDefault ? GameplayAbilityClass : GameplayAbilityClass->CreateDefaultObject();

	static auto ActiveCountOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "ActiveCount", false);

	bool bUseNativeSpecConstructor = Addresses::SpecConstructor;

	if (bUseNativeSpecConstructor)
	{
		static __int64 (*SpecConstructor)(__int64 spec, UObject* Ability, int Level, int InputID, UObject* SourceObject) = decltype(SpecConstructor)(Addresses::SpecConstructor);

		SpecConstructor(__int64(NewSpec), DefaultAbility, 1, -1, SourceObject);
	}
	else
	{
		static auto LevelOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "Level");
		static auto SourceObjectOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "SourceObject");
		static auto InputIDOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "InputID");
		static auto GameplayEffectHandleOffset = FindOffsetStruct("/Script/GameplayAbilities.GameplayAbilitySpec", "GameplayEffectHandle", false);

		((FFastArraySerializerItem*)NewSpec)->MostRecentArrayReplicationKey = -1;
		((FFastArraySerializerItem*)NewSpec)->ReplicationID = -1;
		((FFastArraySerializerItem*)NewSpec)->ReplicationKey = -1;

		NewSpec->GetHandle().Handle = rand(); // proper!
		NewSpec->GetAbility() = DefaultAbility;
		*(int*)(__int64(NewSpec) + LevelOffset) = 1;
		*(int*)(__int64(NewSpec) + InputIDOffset) = -1;
		SetSpecSource(NewSpec, SourceObjectOffset, SourceObject);

		// FActiveGameplayEffectHandle defaults to INDEX_NONE. Left at 0 the game treats it as a real effect handle
		// and rejects every ability in OnGiveAbility ("GameplayEffectHandle had invalid Owning Ability System Component").
		if (GameplayEffectHandleOffset != -1)
			*(int*)(__int64(NewSpec) + GameplayEffectHandleOffset) = -1;
	}

	return NewSpec;
}