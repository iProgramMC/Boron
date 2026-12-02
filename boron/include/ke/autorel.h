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

#define __KE_CAT_IMPL2(a, b) a ## b
#define __KE_CAT2(a, b) __KE_CAT_IMPL2(a, b)
#define KeAutorelease(_Resource, _Callback) \
	KAUTORELEASE_ITEM __KE_CAT2(__KiAutoreleaseItem, __LINE__);            \
	__KE_CAT2(__KiAutoreleaseItem, __LINE__).Callback = (void*) _Callback; \
	__KE_CAT2(__KiAutoreleaseItem, __LINE__).Resource = (void*) _Resource; \
	KiAppendAutoreleaseItem(&__KE_CAT2(__KiAutoreleaseItem, __LINE__));

#define ExAutoreleaseFastMutex(Resource) KeAutorelease(Resource, ExReleaseFastMutex)

#define ExAutoreleaseMemory(Resource) KeAutorelease(Resource, MmFreePool)

void KiAppendAutoreleaseItem(PKAUTORELEASE_ITEM AutoreleaseItem);

void KeStartAutoreleasePool();

void KeEndAutoreleasePool();
