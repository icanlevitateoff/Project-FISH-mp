#pragma once

#include "Object.h"

#include "PersistentObjectPtr.h"
#include "SoftObjectPath.h"
#include "AssetPtr.h"

#include "reboot.h"

struct FSoftObjectPtr : public TPersistentObjectPtr<FSoftObjectPath>
{
public:
};

template<class T = UObject>
struct TSoftObjectPtr
{
public:
	FSoftObjectPtr SoftObjectPtr;

	bool IsValid()
	{
		if (Engine_Version <= 416)
		{
			auto& AssetPtr = *(TAssetPtr<T>*)this;
			return true;
		}
		else
		{
			return SoftObjectPtr.ObjectID.AssetPathName.ComparisonIndex.Value;
		}
	}

	T* Get(UClass* ClassToLoad = nullptr, bool bTryToLoad = false)
	{
		if (Engine_Version <= 416)
		{
			auto& AssetPtr = *(TAssetPtr<T>*)this;
			return AssetPtr.Get();
		}
		else
		{
			if (SoftObjectPtr.ObjectID.AssetPathName.ComparisonIndex.Value <= 0)
				return nullptr;

			auto Path = SoftObjectPtr.ObjectID.GetPathString();

			// A garbage path makes the engine's loader raise a fatal error, so only load real package paths.
			if (Path.empty() || Path[0] != '/' || Path == "None")
				return nullptr;

			for (unsigned char C : Path)
			{
				if (C < 0x20 || C > 0x7E)
					return nullptr;
			}

			// A package-only path ("/Game/X/Y") finds the UPackage, not the asset: point it at "/Game/X/Y.Y".
			if (Path.find('.') == std::string::npos)
				Path += "." + Path.substr(Path.find_last_of('/') + 1);

			if (bTryToLoad)
			{
				return LoadObject<T>(Path, ClassToLoad);
			}

			return FindObject<T>(Path);
		}
	}
};

static inline int GetSoftObjectSize()
{
#ifdef ABOVE_S20
	return Fortnite_Version < 26 ? 0x28 : 0x20;
#endif
	return Engine_Version == 416 ? sizeof(TAssetPtr<void>) : sizeof(TSoftObjectPtr<void>);
}