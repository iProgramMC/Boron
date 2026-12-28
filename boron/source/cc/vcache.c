/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	cc/vcache.c

Abstract:
	This module implements the view cache object for the Boron
	memory manager.

Author:
	iProgramInCpp - 4 June 2025
***/
#include "cci.h"
#include <io.h>
#include <string.h>

// Purge any VADs associated with this FCB, starting at and including a specified offset.
void CcPurgeViewsForFileEx(PFCB Fcb, uint64_t StartOffset64)
{
	// NOTE: This is *only* meant to be called when dereferencing
	// the FCB for the last time, and it's about to be wiped out!
	//
	// However we will still protect against race conditions just in case.
	ExAcquireFastMutex(&Fcb->CacheInfo.ViewCacheMutex, false);

	uintptr_t StartKey = (uintptr_t)(StartOffset64 / VIEW_CACHE_SIZE);

	for (PRBTREE_ENTRY CurrentEntry = GetFirstEntryRbTree(&Fcb->CacheInfo.ViewCache);
		CurrentEntry != NULL;
	)
	{
		PRBTREE_ENTRY Entry = CurrentEntry;
		CurrentEntry = GetNextEntryRbTree(CurrentEntry);

		if (Entry->Key < StartKey) {
			continue;
		}

		RemoveItemRbTree(&Fcb->CacheInfo.ViewCache, Entry);
		ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);

		PMMVAD Vad = CONTAINING_RECORD(Entry, MMVAD, ViewCacheEntry);
		MmUnmapViewOfFileInSystemSpace((void*) Vad->Node.StartVa, false);

		ExAcquireFastMutex(&Fcb->CacheInfo.ViewCacheMutex, false);
	}

	ASSERT(IsEmptyRbTree(&Fcb->CacheInfo.ViewCache));
	ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
}

void CcPurgeViewsForFile(PFCB Fcb)
{
	return CcPurgeViewsForFileEx(Fcb, 0);
}

// NOTE: The view cache mutex needs to be locked.
static BSTATUS CciGetViewOfFile(PFCB Fcb, uint64_t FileOffset, void** ViewOut)
{
	ASSERT(Fcb);

	BSTATUS Status = STATUS_SUCCESS;
	void* View = NULL;

	// First, check if the view already exists.
	PRBTREE_ENTRY Entry = LookUpItemRbTree(&Fcb->CacheInfo.ViewCache, (uintptr_t)(FileOffset / VIEW_CACHE_SIZE));
	if (Entry)
	{
		// Already exists!  Just return it then.
		PMMVAD Vad = CONTAINING_RECORD(Entry, MMVAD, ViewCacheEntry);
		View = (void*) Vad->Node.StartVa;
	}
	else
	{
		// Does not exist.  Try to map it in.
		Status = MmMapViewOfFileInSystemSpace(
			Fcb,
			&View,
			VIEW_CACHE_SIZE,
			MEM_RESERVE | MEM_COMMIT,
			FileOffset & ~(VIEW_CACHE_SIZE - 1),
			PAGE_READ | PAGE_WRITE
		);
	}

	if (SUCCEEDED(Status))
		*ViewOut = View;

	return Status;
}

// Reads the contents of a file and copies them to a buffer.
//
// NOTE: This will always block, because we cannot control when a page
// fault will block or will not block.
BSTATUS CcReadFileMdlFcb(
	PFCB Fcb,
	uint64_t FileOffset,
	PMDL Mdl,
	uintptr_t MdlOffset,
	size_t ByteCount,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	// TODO: Any possible race conditions?!
	BSTATUS Status;
	size_t Size = ByteCount;

	IoStatusBlock->Status = STATUS_SUCCESS;
	IoStatusBlock->BytesRead = 0;

	ASSERT(Fcb);
	ExAcquireFastMutex(&Fcb->CacheInfo.ViewCacheMutex, false);

	// NOTE: This is racy, but trying to read from a file while you're writing to it is inherently
	// racy anyway, so this should be fine.
	//
	// NOTE 2: The length SHOULDN'T change throughout this read operation because:
	// - we should have the FCB locked as shared at least, and
	// - we have the viewcache mutex acquired anyway.
	uint64_t FileLength = AtLoad(Fcb->FileLength);

	while (Size)
	{
		size_t ViewOffset = FileOffset % VIEW_CACHE_SIZE;

		size_t BytesTillEnd = FileLength - FileOffset;
		size_t BytesTillNext = VIEW_CACHE_SIZE - ViewOffset;
		size_t CopyAmount = Size;

		// TODO: we shouldn't apply this fix HERE, but rather, in Io.  However, the fix in Io
		// would be a little bit more complicated, because we'll need to modify the MDL, and I'd
		// rather not have to take care of that right now.
		if (CopyAmount > BytesTillNext) {
			CopyAmount = BytesTillNext;
		}

		if (CopyAmount > BytesTillEnd) {
			CopyAmount = BytesTillEnd;
		}

		if (CopyAmount == 0) {
			break;
		}

		// First of all, look up the view, see if it exists.
		//
		// If it does not exist, CcGetViewOfFile creates one for it.
		void* View = NULL;
		Status = CciGetViewOfFile(Fcb, FileOffset, &View);

		if (FAILED(Status))
		{
			ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
			return Status;
		}

		// The view exists, so let's copy.
		TRY
		{
			MmCopyIntoMdl(Mdl, MdlOffset, (char*)View + ViewOffset, CopyAmount);
		}
		CATCH_ACCESS_FAULT_IN_RANGE (View, (char*) View + ViewOffset)
		{
			uintptr_t FaultAddress = KeGetAccessViolationParameters()->FaultAddress;
			uintptr_t ViewStart = (uintptr_t) View;

			// Everything between ViewStart and FaultAddress should've been read.
			size_t ReadCount = FaultAddress - ViewStart;
			IoStatusBlock->BytesRead += ReadCount;
			return (IoStatusBlock->Status = KeGetAccessViolationParameters()->FaultReason);
		}
		OR_RETHROW;

		MdlOffset += CopyAmount;
		FileOffset += CopyAmount;
		Size -= CopyAmount;
		IoStatusBlock->BytesRead += CopyAmount;
	}

	ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
	return STATUS_SUCCESS;
}

BSTATUS CcReadFileMdl(
	PFILE_OBJECT FileObject,
	uint64_t FileOffset,
	PMDL Mdl,
	uintptr_t MdlOffset,
	size_t ByteCount,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	return CcReadFileMdlFcb(
		FileObject->Fcb,
		FileOffset,
		Mdl,
		MdlOffset,
		ByteCount,
		IoStatusBlock
	);
}

// Reads the contents of a file and copies them to a buffer.
BSTATUS CcReadFileCopy(
	PFILE_OBJECT FileObject,
	uint64_t FileOffset,
	void* Buffer,
	size_t Size,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	PMDL Mdl;
	BSTATUS Status;

	Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, KeGetPreviousMode(), true);
	if (FAILED(Status))
		return Status;

	Status = CcReadFileMdl(FileObject, FileOffset, Mdl, 0, Size, IoStatusBlock);

	MmFreeMdl(Mdl);

	return Status;
}

BSTATUS CcReadFileCopyFcb(
	PFCB Fcb,
	uint64_t FileOffset,
	void* Buffer,
	size_t Size,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	PMDL Mdl;
	BSTATUS Status;

	Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, KeGetPreviousMode(), true);
	if (FAILED(Status))
		return Status;

	Status = CcReadFileMdlFcb(Fcb, FileOffset, Mdl, 0, Size, IoStatusBlock);

	MmFreeMdl(Mdl);

	return Status;
}

void CcMarkFileModified(PFCB Fcb, uint64_t FileOffset, size_t SizeBytes)
{
	if (SizeBytes == 0) {
		return;
	}

	uint64_t SectionOffsetStart = FileOffset / PAGE_SIZE;
	uint64_t SectionOffsetEnd = (FileOffset + SizeBytes - 1) / PAGE_SIZE;

	for (uint64_t i = SectionOffsetStart; i <= SectionOffsetEnd; i++)
	{
		(void) IoSetPageModifiedFcb(Fcb, i);
	}
}

// Intended for block devices that have specified a block size through their IO_CACHE_INFO.
//
// This function may fail for an out-of-memory reason, so DO NOT invoke it in the paging
// codepath at all!
bool CcMarkBlockDeviceModified(PFCB Fcb, uint64_t FileOffset, size_t SizeBytes)
{
	size_t BlockSize = Fcb->CacheInfo.BlockSize;
	if (BlockSize == 0)
	{
		// No block size specified, there is no reason to continue.
		return true;
	}

	uint64_t EndFileOffset = FileOffset + SizeBytes - 1;

	uint64_t StartBlockOffset = FileOffset / BlockSize;
	uint64_t EndBlockOffset = EndFileOffset / BlockSize;

	return IoSetRangeModifiedCacheInfo(
		&Fcb->CacheInfo,
		StartBlockOffset,
		EndBlockOffset - StartBlockOffset + 1
	);
}

// Writes the contents of a buffer to a file through an MDL.
//
// NOTE: This will always block, because we cannot control when a page
// fault will block or will not block.
//
// NOTE: If Mdl is NULL, then writes zeroes instead.
BSTATUS CcWriteFileMdlFcb(
	PFCB Fcb,
	uint64_t FileOffset,
	PMDL Mdl,
	uintptr_t MdlOffset,
	size_t ByteCount,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	// TODO: Any possible race conditions?!
	//
	// NOTE: Expansion of the file should be handled in IopWriteFile, which calls this.

	BSTATUS Status;
	size_t Size = ByteCount;

	IoStatusBlock->Status = STATUS_SUCCESS;
	IoStatusBlock->BytesWritten = 0;

	ASSERT(Fcb);
	ExAcquireFastMutex(&Fcb->CacheInfo.ViewCacheMutex, false);

	// Do this before anything else.  The order of operations is important: if we marked the _pages_
	// modified first, they could see the blocks modified bitmap and think "oh, nothing to write!?"
	// and bail before we get to write things.  Also, this can fail, so if we already wrote data but
	// have no way to signal that it was written, we're screwed and will lose data.
	if (!CcMarkBlockDeviceModified(Fcb, FileOffset, ByteCount))
	{
		// The write can't happen because the block device can't have this range of memory modified.
		//
		// However, this only pertains to filesystem metadata, which you don't need access to
		// to perform pageout (unless you plan on expanding the pagefile(s)!?  TODO: think about
		// this carefully.)
		DbgPrint("ERROR: CcWriteFileMdl: Cannot mark block device as modified, out of memory.");
		ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
		return STATUS_INSUFFICIENT_MEMORY;
	}

	while (Size)
	{
		size_t ViewOffset = FileOffset % VIEW_CACHE_SIZE;

		size_t BytesTillNext = VIEW_CACHE_SIZE - ViewOffset;
		size_t CopyAmount;

		if (Size < BytesTillNext)
			CopyAmount = Size;
		else
			CopyAmount = BytesTillNext;

		// First of all, look up the view, see if it exists.
		//
		// If it does not exist, CcGetViewOfFile creates one for it.
		void* View = NULL;
		Status = CciGetViewOfFile(Fcb, FileOffset, &View);

		if (FAILED(Status))
		{
			ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
			return Status;
		}

		// The view exists, so let's write.
		//
		// TODO: Optimize this so that no I/O is performed when the whole page is going to
		// be written anyway.
		TRY
		{
			if (Mdl) {
				MmCopyFromMdl(Mdl, MdlOffset, (char*)View + ViewOffset, CopyAmount);
			} else {
				memset((char*) View + ViewOffset, 0, CopyAmount);
			}
		}
		CATCH_ACCESS_FAULT_IN_RANGE (View, (char*) View + ViewOffset)
		{
			uintptr_t FaultAddress = KeGetAccessViolationParameters()->FaultAddress;
			uintptr_t ViewStart = (uintptr_t) View;

			// Everything between ViewStart and FaultAddress should've been written.
			size_t WrittenCount = FaultAddress - ViewStart;

			if (WrittenCount)
			{
				CcMarkFileModified(Fcb, FileOffset, WrittenCount);
				IoStatusBlock->BytesWritten += WrittenCount;
			}

			return (IoStatusBlock->Status = KeGetAccessViolationParameters()->FaultReason);
		}
		OR_RETHROW;

		CcMarkFileModified(Fcb, FileOffset, CopyAmount);

		MdlOffset += CopyAmount;
		FileOffset += CopyAmount;
		Size -= CopyAmount;
		IoStatusBlock->BytesWritten += CopyAmount;
	}

	ExReleaseFastMutex(&Fcb->CacheInfo.ViewCacheMutex);
	return STATUS_SUCCESS;
}

BSTATUS CcWriteFileMdl(
	PFILE_OBJECT FileObject,
	uint64_t FileOffset,
	PMDL Mdl,
	uintptr_t MdlOffset,
	size_t ByteCount,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	return CcWriteFileMdlFcb(
		FileObject->Fcb,
		FileOffset,
		Mdl,
		MdlOffset,
		ByteCount,
		IoStatusBlock
	);
}

// Writes an arbitrary non-MDL buffer to file.
BSTATUS CcWriteFileCopy(
	PFILE_OBJECT FileObject,
	uint64_t FileOffset,
	const void* Buffer,
	size_t Size,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	PMDL Mdl;
	BSTATUS Status;

	Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, KeGetPreviousMode(), false);
	if (FAILED(Status))
		return Status;

	Status = CcWriteFileMdl(FileObject, FileOffset, Mdl, 0, Size, IoStatusBlock);

	MmFreeMdl(Mdl);

	return Status;
}

BSTATUS CcWriteFileCopyFcb(
	PFCB Fcb,
	uint64_t FileOffset,
	const void* Buffer,
	size_t Size,
	PIO_STATUS_BLOCK IoStatusBlock
)
{
	PMDL Mdl;
	BSTATUS Status;

	Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, KeGetPreviousMode(), false);
	if (FAILED(Status))
		return Status;

	Status = CcWriteFileMdlFcb(Fcb, FileOffset, Mdl, 0, Size, IoStatusBlock);

	MmFreeMdl(Mdl);

	return Status;
}
