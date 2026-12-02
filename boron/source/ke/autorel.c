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

void KiAppendAutoreleaseItem(PKAUTORELEASE_ITEM AutoreleaseItem)
{
	PKTHREAD Thread = KeGetCurrentThread();

	ASSERT(Thread->AutoreleasePoolDepth != 0 && "KeStartAutoreleasePool must have been called.");
	AutoreleaseItem->Depth = Thread->AutoreleasePoolDepth;
	InsertHeadList(&Thread->AutoreleasePoolList, &AutoreleaseItem->ListEntry);
}

void KeStartAutoreleasePool()
{
	PKTHREAD Thread = KeGetCurrentThread();
	Thread->AutoreleasePoolDepth++;
}

void KeEndAutoreleasePool()
{
	PKTHREAD Thread = KeGetCurrentThread();

	PLIST_ENTRY ListEntry = Thread->AutoreleasePoolList.Flink;
	while (ListEntry != &Thread->AutoreleasePoolList)
	{
		PKAUTORELEASE_ITEM AutoreleaseItem = CONTAINING_RECORD(ListEntry, KAUTORELEASE_ITEM, ListEntry);
		if (AutoreleaseItem->Depth != Thread->AutoreleasePoolDepth)
		{
			ASSERT(AutoreleaseItem->Depth < Thread->AutoreleasePoolDepth && "Bad depth sorting in autorelease pool list.");
			break;
		}

		ListEntry = ListEntry->Flink;

		RemoveEntryList(&AutoreleaseItem->ListEntry);
		AutoreleaseItem->Callback(AutoreleaseItem->Resource);
	}

	Thread->AutoreleasePoolDepth--;
}
