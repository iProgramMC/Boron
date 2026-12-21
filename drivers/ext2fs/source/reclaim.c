/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	reclaim.c

Abstract:
	This module implements the ext2 inode reclamation thread.

Author:
	iProgramInCpp - 20 December 2026
***/
#include "ext2.h"
#include "inode.h"

NO_RETURN
void Ext2ReclaimThread(void* Context)
{
	bool Wait = false;
	PEXT2_FILE_SYSTEM FileSystem = Context;

	BSTATUS Status;

	// TODO: Allow this thread to exit, and flush all loaded inodes to disk during shutdown.
	while (true)
	{
		Status = KeWaitForSingleObject(
			&FileSystem->DeletionListSemaphore,
			false,            // Alertable
			TIMEOUT_INFINITE, // TimeoutMS
			MODE_KERNEL       // WaitMode
		);

		if (FAILED(Status)) {
			DbgPrint(
				"Ext2ReclaimThread: Failed to wait on deletion list semaphore: %s",
				RtlGetStatusString(Status)
			);
			continue;
		}

		if (FileSystem->TerminateReclamationThread) {
			break;
		}

		// Remove an entry to free.
		ExAcquireFastMutex(&FileSystem->InodeTreeMutex, false);
		PLIST_ENTRY Item = FileSystem->DeletionListHead.Flink;
		RemoveHeadList(&FileSystem->DeletionListHead);
		ExReleaseFastMutex(&FileSystem->InodeTreeMutex);

		// It should have a reference count and a link count of zero.
		PEXT2_FCB_EXT Ext = CONTAINING_RECORD(Item, EXT2_FCB_EXT, DeletionListEntry);
		PFCB Fcb = FCB(Ext);
		ASSERT(Ext->ReferenceCount == 0);
		ASSERT(Ext->Inode.LinkCount == 0);
		ASSERT(Ext->OwnerFS == FileSystem);

		// Resize this inode to 0 bytes.
		DbgPrint("Ext2ReclaimThread: Inode %u being resized to 0 bytes", Ext->InodeNumber);
		Status = Ext2ResizeFile(Fcb, 0);
		if (FAILED(Status))
		{
			DbgPrint("Ext2ReclaimThread: Could not resize inode %u to 0 bytes. %s", RtlGetStatusString(Status));
			goto FailureCondition;
		}

		// Flush this inode's cache and metadata.
		//
		// TODO: Maybe we should just clear its cache without flushing to disk.
		DbgPrint("Ext2ReclaimThread: Inode %u flushing file cache", Ext->InodeNumber);
		MmFlushFileCache(Fcb);

		DbgPrint("Ext2ReclaimThread: Inode %u flushing metadata", Ext->InodeNumber);
		Ext2FlushMetadata(Fcb);

		// Mark this inode's slot in the bitmap as free.
		DbgPrint("Ext2ReclaimThread: Inode %u, being marked as free", Ext->InodeNumber);
		Ext2FreeInodeNumber(FileSystem, Ext->InodeNumber, Fcb->FileType == FILE_TYPE_DIRECTORY);

		// Finally, perform all the rest of the freeing operations, and move on to the next inode.
		DbgPrint("Ext2ReclaimThread: Inode %u, freeing memory", Ext->InodeNumber);
		ObDereferenceObject(FileSystem);
		ExDeinitializeRwLock(&Ext->BlockRwlock);
		IoFreeFcb(Fcb);
		continue;

	FailureCondition:
		// re-insert it at the tail and try again.
		ExAcquireFastMutex(&FileSystem->InodeTreeMutex, false);

		Wait = IsListEmpty(&FileSystem->DeletionListHead);
		InsertTailList(&FileSystem->DeletionListHead, &Ext->DeletionListEntry);

		KeReleaseSemaphore(&FileSystem->DeletionListSemaphore, 1, RECLAIM_INCREMENT);

		ExReleaseFastMutex(&FileSystem->InodeTreeMutex);

		if (Wait) {
			OSSleep(2000);
		}
	}

	PsTerminateThread();
}
