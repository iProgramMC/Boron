/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	mm/mpw.c

Abstract:
	This module implements the Boron modified page writer and
	its utilitary functions.

Author:
	iProgramInCpp - 10 August 2025
***/
#include "mi.h"
#include <io.h>
#include <ps.h>
#include <cc.h>

// The modified page writer system will be implemented in two halves:
//
// - The modified page writer worker, which writes modified file backed pages
// - The pagefile writer worker, which writes pages to page files
//
// This distinction is important because the modified page writer can cause
// page faults which can result in demand for free pages, but there could be
// no free pages available, which would result in a deadlock.  Separating
// the two systems allows the modified page writer to block without affecting
// ongoing page file write operations.

KEVENT MmModifiedPageWriterEvent;
PETHREAD MmModifiedPageWriterThread;

volatile bool MmModifiedPageWriterShuttingDown = false;

static BSTATUS MiFlushModifiedPage(MMPFN Pfn)
{
	PMMPFDBE Pfdbe = MmGetPageFrameFromPFN(Pfn);

	PFCB Fcb = PFDBE_Fcb(Pfdbe);
	uint64_t Offset = PFDBE_Offset(Pfdbe) * PAGE_SIZE;

	BSTATUS Status = IoPerformModifiedPageWrite(Fcb, Pfn, Offset);

	if (Status == STATUS_UNSUPPORTED_FUNCTION)
	{
		DbgPrint(
			"MiFlushModifiedPage FAILED with unsupported function. FCB %p has source location %s:%d",
			Fcb,
			Fcb->SourceFileName,
			Fcb->SourceLineNumber
		);

		ASSERT(!"This should NOT happen.");
	}

	return Status;
}

NO_RETURN
void MmModifiedPageWriterWorker(UNUSED void* Context)
{
	BSTATUS Status;

	while (true)
	{
		Status = KeWaitForSingleObject(
			&MmModifiedPageWriterEvent,
			false,
			TIMEOUT_INFINITE,
			MODE_KERNEL
		);

		if (MmModifiedPageWriterShuttingDown)
			break;

		KIPL Ipl = MiLockPfdb();

		while (true)
		{
			DbgPrint("Modified page writer is awake and ready to flush data!");

			MMPFN Pfn = MiRemoveOneModifiedPfn();
			if (Pfn == PFN_INVALID)
			{
				MiUnlockPfdb(Ipl);
				break;
			}

			PMMPFDBE Pfdbe = MmGetPageFrameFromPFN(Pfn);

			if (!Pfdbe->Modified)
			{
				DbgPrint("MPW: Pfn %d was in modified list but isn't modified?", Pfn);
				MiTransformPageToStandbyPfn(Pfn);
				continue;
			}

			// Clear the modified flag, and increase the reference count of the page by one.
			// This is so that in the event that the page is freed with MmFreePhysicalPage,
			// the page won't be added back to the modified list.
			Pfdbe->RefCount++;
			Pfdbe->Modified = false;

			// The PFDBE is modified, start writing its contents to memory.  Then, transform the page
			// into standby (if it wasn't faulted in afterwards), and move on to the next page.
			MiUnlockPfdb(Ipl);

			// As of this point, this PFDBE has a reference count of zero, its type is PF_TYPE_USED,
			// and the only reference to it is a weak one in the page cache. Now, since we have
			// unlocked the page frame database lock, additional references may be added to this page.
			// This doesn't matter.
			//
			// For example, when a program throws a page fault, and this page is brought into use,
			// its Modified flag will be kept as one, its reference count will be increased, and it
			// won't be added to the modified page list. If it's fully unmapped again by the time we
			// finish this IO operation, then the page will be re-added to the modified page list.
			//
			// However, even after all of that, if we attempt to call MiTransformPageToStandbyPfn,
			// STILL, nothing will happen, because the page was modified *after* we started the IO
			// process.  At worst, data that is partially written is written to disk for a bit, and
			// then the actual data that was meant to be written, is written.

			// Flush the page frame to disk.
			Status = MiFlushModifiedPage(Pfn);

			Ipl = MiLockPfdb();

			// Remove the reference we added.
			Pfdbe->RefCount--;

			if (FAILED(Status))
			{
				// ERROR: At this point writing has failed.  Log it, re-insert it at the end of the
				// queue and move on.
				//
				// TODO: Sleep if the only PFNs are once that failed to be written.  Otherwise, this
				// may end up in an infinite loop that uses 100% of one CPU.
				DbgPrint(
					"MmModifiedPageWriterWorker ERROR: Cannot write PFN %d to backing store. "
					"Failure status: %d (%s)",
					Pfn,
					Status,
					RtlGetStatusString(Status)
				);

				Pfdbe->Modified = true;

				MiReinsertIntoModifiedList(Pfn);
			}
			else
			{
				// Mark it as standby.
				MiTransformPageToStandbyPfn(Pfn);
			}
		}
	}

	DbgPrint("MmModifiedPageWriterWorker: Shutting down.");
	KeTerminateThread(1);
}

void MmStartFlushingModifiedPages()
{
	KeSetEvent(&MmModifiedPageWriterEvent, 100);
}

void MmModifiedPageWriterShutDown()
{
	// Prepares the modified page writer for shutdown.
	for (int i = 0; i < 3; i++)
	{
		DbgPrint("Waking up modified page writer (%d/%d)", i + 1, 3);
		MmStartFlushingModifiedPages();
		OSSleep(1000);
	}

	// While it's flushing modified pages, set the shutdown flag.
	DbgPrint("Waiting for modified page writer to shut down");
	MmModifiedPageWriterShuttingDown = true;
	MmStartFlushingModifiedPages();
	OSSleep(1000);

	DbgPrint("Waiting for modified page writer to finish everything.");
	KeWaitForSingleObject(MmModifiedPageWriterThread, false, TIMEOUT_INFINITE, MODE_KERNEL);

	DbgPrint("Modified page writer has completely shut down.");
}

INIT
void MmInitializeModifiedPageWriter()
{
	KeInitializeEvent(&MmModifiedPageWriterEvent, EVENT_SYNCHRONIZATION, false);

	PETHREAD Thread;

	BSTATUS Status = PsCreateSystemThreadFast(
		&Thread,
		MmModifiedPageWriterWorker,
		NULL,
		false
	);

	if (FAILED(Status))
	{
		KeCrash(
			"ERROR: Could not launch modified page writer worker: %d (%s)",
			Status,
			RtlGetStatusString(Status)
		);
	}

	// TODO: The object manager reaper worker has real time priority.
	// Do we want this worker to have real time priority too?

	MmModifiedPageWriterThread = Thread;
}

typedef struct
{
	uint64_t MinOffset;
	uint64_t MaxOffset;
}
MM_FLUSH_CACHE_FILTER_CONTEXT, *PMM_FLUSH_CACHE_FILTER_CONTEXT;

bool MmpFlushFileCacheFilter(MMPFN Pfn, uint64_t Offset, void* FilterContext)
{
	if (Pfn == PFN_INVALID) {
		return false;
	}

	if (FilterContext) {
		PMM_FLUSH_CACHE_FILTER_CONTEXT Context = FilterContext;
		if (Offset < Context->MinOffset || Offset > Context->MaxOffset) {
			return false;
		}
	}

	KIPL Ipl = MiLockPfdb();
	bool IsModified = MmGetPageFrameFromPFN(Pfn)->Modified;
	MiUnlockPfdb(Ipl);

	return IsModified;
}

BSTATUS MmpFlushFileCacheProcessEntry(MMPFN Pfn, uint64_t Offset, void* ProcessEntryContext)
{
#ifdef DEBUG
	uint64_t PfdbeOffset;
	KIPL Ipl = MiLockPfdb();
	PfdbeOffset = PFDBE_Offset(MmGetPageFrameFromPFN(Pfn));
	MiUnlockPfdb(Ipl);
	ASSERT(Offset == PfdbeOffset && "These should match.  Did you screw up the SLA structure?");
#endif

	return IoPerformModifiedPageWrite(
		(PFCB) ProcessEntryContext,
		Pfn,
		Offset * PAGE_SIZE
	);
}

//
// Flushes a file's cache directly to its backing store.
//
// This involves scanning a file's page cache for modified pages and flushing them
// to disk.  It does NOT involve resetting the modified state of a page, because
// scanning every process' mappings to remove the writable flag from the PTEs would
// be too expensive.
//
BSTATUS MmFlushFileCache(PFCB Fcb)
{
	return MmForEachEntryCcb(
		&Fcb->CacheInfo.PageCache,
		MmpFlushFileCacheFilter,
		MmpFlushFileCacheProcessEntry,
		NULL, // FilterContext
		Fcb   // ProcessEntryContext
	);
}

//
// Flushes a portion of a file's cache directly to its backing store.
//
// Same as MmFlushFileCache, but takes in an additional range.
//
BSTATUS MmFlushFileCacheEx(PFCB Fcb, uint64_t StartOffset, size_t SizeBytes)
{
	MM_FLUSH_CACHE_FILTER_CONTEXT FilterContext;
	FilterContext.MinOffset = StartOffset / PAGE_SIZE;
	FilterContext.MaxOffset = (StartOffset + SizeBytes - 1) / PAGE_SIZE;

	return MmForEachEntryCcb(
		&Fcb->CacheInfo.PageCache,
		MmpFlushFileCacheFilter,
		MmpFlushFileCacheProcessEntry,
		&FilterContext,
		Fcb // ProcessEntryContext
	);
}

bool MmpTruncateFileCacheFilter(MMPFN Pfn, uint64_t Offset, void* FilterContext)
{
	if (Pfn == PFN_INVALID) {
		return false;
	}

	uint64_t* StartPageIndex = (uint64_t*) FilterContext;
	return Offset >= *StartPageIndex;
}

BSTATUS MmpTruncateFileCacheProcessEntry(MMPFN Pfn, uint64_t Offset, UNUSED void* ProcessEntryContext)
{
#ifdef DEBUG
	uint64_t PfdbeOffset;
	KIPL Ipl = MiLockPfdb();
	PfdbeOffset = PFDBE_Offset(MmGetPageFrameFromPFN(Pfn));
	MiUnlockPfdb(Ipl);
	ASSERT(Offset == PfdbeOffset && "These should match.  Did you screw up the SLA structure?");
#endif

	// TODO: tear this page out of each process' page table... for now it just becomes
	// anonymous memory.
	//
	// NOTE: Since we're holding a WEAK reference to this page, we don't need to call
	// MmFreePhysicalPage.
	MmRelinquishPageFromCache(Pfn);
	return STATUS_REMOVE_ENTRY;
}

//
// Truncates a region of the file cache, freeing every page beyond a certain offset.
//
void MmTruncateFileCache(PFCB Fcb, uint64_t StartOffset)
{
	UNUSED BSTATUS Status;
	uint64_t StartPageIndex = (StartOffset + PAGE_SIZE - 1) / PAGE_SIZE;

	Status = MmForEachEntryCcb(
		&Fcb->CacheInfo.PageCache,
		MmpTruncateFileCacheFilter,
		MmpTruncateFileCacheProcessEntry,
		&StartPageIndex,
		Fcb
	);

	// TODO: To get around an issue in IoSetPageModifiedFcb, wipe all the viewcaches beyond
	// this offset, including at this offset.
	CcPurgeViewsForFileEx(Fcb, StartOffset);

	ASSERT(SUCCEEDED(Status));
}
