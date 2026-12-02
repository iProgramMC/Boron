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
	LIST_ENTRY ListEntry;
	int Depth;
	KAUTORELEASE_CALLBACK Callback;
	void* Resource;
}
KAUTORELEASE_ITEM, *PKAUTORELEASE_ITEM;

#define KeAutorelease(Resource, Callback) \
	KAUTORELEASE_ITEM __AutoreleaseItem_##__LINE__;           \
	__AutoreleaseItem_##__LINE__.Callback = (void*) Callback; \
	__AutoreleaseItem_##__LINE__.Resource = (void*) Resource; \
	KiAppendAutoreleaseItem(&__AutoreleaseItem_##__LINE__);

#define ExAutoreleaseFastMutex(Resource) KeAutorelease(Resource, ExReleaseFastMutex)

#define ExAutoreleaseMemory(Resource) KeAutorelease(Resource, MmFreePool)

void KiAppendAutoreleaseItem(PKAUTORELEASE_ITEM AutoreleaseItem);

void KeStartAutoreleasePool();

void KeEndAutoreleasePool();
