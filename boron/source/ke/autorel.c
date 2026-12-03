/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/autorel.c

Abstract:
	This module implements the autorelease pool structure
	for Boron.

Author:
	iProgramInCpp - 1 December 2026
***/
#include <ke.h>

void KeStartAutoreleasePool(PKAUTORELEASE_POOL Pool)
{
	PKTHREAD Thread = KeGetCurrentThread();

	Thread->AutoreleasePoolDepth++;

	InsertHeadList(&Thread->AutoreleasePoolList, &Pool->ListEntry);
}

void KeEndAutoreleasePool(UNUSED PKAUTORELEASE_POOL PoolCheck)
{
	PKTHREAD Thread = KeGetCurrentThread();

	PKAUTORELEASE_POOL Pool = CONTAINING_RECORD(
		Thread->AutoreleasePoolList.Flink,
		KAUTORELEASE_POOL,
		ListEntry
	);

#ifdef DEBUG
	ASSERT((!PoolCheck || Pool == PoolCheck)
		&& "An autorelease pool that wasn't at the top of the stack was ended");
#endif

	for (int i = 0; i < Pool->ItemCount; i++)
	{
		PKAUTORELEASE_ITEM Item = &Pool->Items[i];
		Item->Callback(Item->Resource);
	}

	RemoveEntryList(&Pool->ListEntry);

	Thread->AutoreleasePoolDepth--;
}

#ifdef DEBUG
void KeAutoreleaseDebug(void* Resource, void* Callback, const char* FileName, int LineNumber)
#else
void KeAutorelease(void* Resource, void* Callback)
#endif
{
	PKTHREAD Thread = KeGetCurrentThread();
	PKAUTORELEASE_POOL Pool = CONTAINING_RECORD(
		Thread->AutoreleasePoolList.Flink,
		KAUTORELEASE_POOL,
		ListEntry
	);

	if (Pool->Capacity <= Pool->ItemCount)
	{
		const char* MessageDebug =
			"KeAutorelease: Resource %p cannot be retained for auto-release, leaking.  "
			"The current autorelease pool's capacity (of %d items) was exhausted.  "
			"(Called from %s:%d)";
		const char* MessageRelease =
			"KeAutorelease: Resource %p cannot be retained for auto-release, leaking.  "
			"The current autorelease pool's capacity (of %d items) was exhausted.  "
			"(Called from %p)";

		DbgPrint(MessageDebug, Resource, Pool->Capacity, FileName, LineNumber);
	#ifdef DEBUG
		(void) MessageRelease;
		LogMsg(MessageDebug, Resource, Pool->Capacity, FileName, LineNumber);
	#else
		(void) MessageDebug;
		LogMsg(MessageRelease, Resource, Pool->Capacity, CallerAddress());
	#endif
		return;
	}

	PKAUTORELEASE_ITEM Item = &Pool->Items[Pool->ItemCount++];

	Item->Resource = Resource;
	Item->Callback = Callback;
#ifdef DEBUG
	Item->FileName = FileName;
	Item->LineNumber = LineNumber;
#endif
}

void KePerformAutoreleaseEarly(void* Resource, bool DoCallback)
{
	PKTHREAD Thread = KeGetCurrentThread();
	PKAUTORELEASE_POOL Pool = CONTAINING_RECORD(
		Thread->AutoreleasePoolList.Flink,
		KAUTORELEASE_POOL,
		ListEntry
	);

	for (int i = 0; i < Pool->ItemCount; i++)
	{
		PKAUTORELEASE_ITEM Item = &Pool->Items[i];
		if (Item->Resource != Resource)
			continue;

		if (DoCallback) {
			Item->Callback(Item->Resource);
		}

		PKAUTORELEASE_ITEM LastItem = &Pool->Items[--Pool->ItemCount];
		*Item = *LastItem;

	#ifdef DEBUG
		LastItem->Resource = NULL;
		LastItem->Callback = NULL;
	#endif
	}
}
