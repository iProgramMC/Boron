/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/autorel.h

Abstract:
	This header file contains the implementation details of the
	Autorelease Pool in Boron.

	Resources can be added to the current autorelease pool with
	KeAutorelease(Resource, ReleaseCallback), or with specialized
	autoreleasing macros.

Author:
	iProgramInCpp - 1 December 2026
***/
#pragma once

typedef void(*KAUTORELEASE_CALLBACK)(void* Resource);

typedef struct
{
	KAUTORELEASE_CALLBACK Callback;
	void* Resource;
#ifdef DEBUG
	const char* FileName;
	int LineNumber;
#endif
}
KAUTORELEASE_ITEM, *PKAUTORELEASE_ITEM;

typedef struct
{
	LIST_ENTRY ListEntry;
	PKAUTORELEASE_ITEM Items;
	short ItemCount;
	short Capacity;
}
KAUTORELEASE_POOL, *PKAUTORELEASE_POOL;

#ifdef DEBUG

void KeAutoreleaseDebug(void* Resource, void* Callback, const char* FileName, int LineNumber);

#define KeAutorelease(Resource, Callback) KeAutoreleaseDebug(Resource, Callback, __FILE__, __LINE__)

#else

void KeAutorelease(void* Resource, void* Callback);

#endif

#define ExAutoreleaseFastMutex(Resource) KeAutorelease(Resource, ExReleaseFastMutex)

#define ExAutoreleaseMemory(Resource) KeAutorelease(Resource, MmFreePool)

#define ExAutoreleaseObject(Resource) KeAutorelease(Resource, ObDereferenceObject)

void KeStartAutoreleasePool(PKAUTORELEASE_POOL Pool);

// The Pool parameter is optional, and used for debug checking.  This routine
// will always pop the uppermost autorelease pool in the autorelease stack.
void KeEndAutoreleasePool(UNUSED PKAUTORELEASE_POOL PoolCheck);

// Removes a resource early from the top-most autorelease pool.  If DoCallback is
// called, the resource is released using the provided callback.
void KePerformAutoreleaseEarly(void* Resource, bool DoCallback);
