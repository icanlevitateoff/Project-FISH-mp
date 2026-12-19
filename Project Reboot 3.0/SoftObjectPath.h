#pragma once

#include "NameTypes.h"
#include "UnrealString.h"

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

		if (AssetName.ComparisonIndex.Value > 0)
			return Package + "." + AssetName.ToString();

		return Package;
#else
		return AssetPathName.ToString();
#endif
	}
};