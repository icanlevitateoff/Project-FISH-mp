#pragma once

#include "WeakObjectPtr.h"

template<class TObjectID>
struct TPersistentObjectPtr
{
public:
	/** Once the object has been noticed to be loaded, this is set to the object weak pointer **/
	mutable FWeakObjectPtr	WeakPtr;
#ifdef ABOVE_S20
	// What follows depends on the build, so ObjectID finds its place itself. Up to 25.30 a TagAtLastTest and padding come first
	// (28 bytes in all, in hex), 26.00 (UE 5.3) dropped them (20). With one fixed place no loot table row of 24.40 had an item.
	alignas(8) unsigned char	Rest[0x20];

	TObjectID& GetObjectID() const
	{
		return *(TObjectID*)(__int64(this) + (Fortnite_Version < 26 ? 0x10 : 0x8));
	}

	__declspec(property(get = GetObjectID)) TObjectID ObjectID;
#else
	/** Compared to CurrentAnnotationTag and if they are not equal, a guid search will be performed **/
	mutable int			TagAtLastTest;
	/** Guid for the object this pointer points to or will point to. **/
	TObjectID				ObjectID;
#endif
};
