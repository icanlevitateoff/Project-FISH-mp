#pragma once

#include "WeakObjectPtr.h"

template<class TObjectID>
struct TPersistentObjectPtr
{
public:
	/** Once the object has been noticed to be loaded, this is set to the object weak pointer **/
	mutable FWeakObjectPtr	WeakPtr;
#ifndef ABOVE_S20 // UE 5.1+ (Fortnite 20+) removed it; keeping it shifted every soft pointer by 8 bytes.
	/** Compared to CurrentAnnotationTag and if they are not equal, a guid search will be performed **/
	mutable int			TagAtLastTest;
#endif
	/** Guid for the object this pointer points to or will point to. **/
	TObjectID				ObjectID;
};