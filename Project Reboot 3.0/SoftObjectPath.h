#pragma once

#include "NameTypes.h"
#include "UnrealString.h"

// 26.30 has names of 4 bytes, ours are 8. (Object.cpp)
bool AreNamesFourBytes();

// Whether the asset has a name of its own in a path. On 21.10 what we have there is the address of the path's text, and reading
// that as a name crashed the server at the first chest. (Object.cpp)
bool HasPathAssetName();

struct FSoftObjectPath
{
public:
	/** Asset path, patch to a top level object in a package. This is /package/path.assetname */
	FName AssetPathName; // UE 5.1+ (Fortnite 20+): FTopLevelAssetPath, so this is only the package name.
#ifdef ABOVE_S20
	FName AssetName;
#endif

	/** Optional FString for subobject within an asset. This is the sub path after the : */
	FString SubPathString;

	// "/package/path.assetname" on every engine version.
	std::string GetPathString() const
	{
#ifdef ABOVE_S20
		auto Package = AssetPathName.ToString();

		// One name for the whole path. The place after it is then only filler, which can hold anything: reading it as the asset's
		// name crashed the server now and then on 22.30, while bots got their skins.
		if (Package.find('.') != std::string::npos)
			return Package;

		// Then the asset's name sits where our names have their number. Without it "/X/Car.Car_C" became "/X/Car.Car", so no
		// blueprint class behind a soft pointer ever loaded (all cars, for one).
		if (AreNamesFourBytes())
		{
			FName Asset{};
			Asset.ComparisonIndex.Value = AssetPathName.Number;
			return Asset.ComparisonIndex.Value ? Package + "." + Asset.ToString() : Package;
		}

		if (HasPathAssetName() && AssetName.ComparisonIndex.Value > 0)
			return Package + "." + AssetName.ToString();

		return Package;
#else
		return AssetPathName.ToString();
#endif
	}
};