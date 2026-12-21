/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	io/fcb.c

Abstract:
	This module implements the I/O manager specific part of the FCB structure.

Author:
	iProgramInCpp - 29 June 2024
***/
#include "iop.h"

#ifdef DEBUG
PFCB IoAllocateFcbDebug(
	void* UniqueFSID,
	PIO_DISPATCH_TABLE Dispatch,
	size_t ExtensionSize,
	bool NonPaged,
	const char* SourceFileName,
	int SourceLineNumber
)
#else
PFCB IoAllocateFcb(
	void* UniqueFSID,
	PIO_DISPATCH_TABLE Dispatch,
	size_t ExtensionSize,
	bool NonPaged
)
#endif
{
	// Allocate the actual FCB object.
	PFCB Fcb = MmAllocatePool (NonPaged ? POOL_NONPAGED : POOL_PAGED, sizeof(FCB) + ExtensionSize);

	if (!Fcb)
		return NULL;

	Fcb->UniqueFSID    = UniqueFSID;
	Fcb->DispatchTable = Dispatch;
	Fcb->ExtensionSize = ExtensionSize;

	Fcb->BlockSizeLog = 0;

#ifdef DEBUG
	Fcb->SourceFileName = SourceFileName;
	Fcb->SourceLineNumber = SourceLineNumber;
#endif

	ExInitializeRwLock(&Fcb->RwLock);
	IoInitializeCacheInfo(&Fcb->CacheInfo);

	memset(Fcb->Extension, 0, Fcb->ExtensionSize);
	return Fcb;
}

void IoFreeFcb(PFCB Fcb)
{
	ExDeinitializeRwLock(&Fcb->RwLock);
	IoTeardownCacheInfo(&Fcb->CacheInfo);
	MmFreePool(Fcb);
}

void IoReferenceFcb(PFCB Fcb)
{
	IO_REFERENCE_METHOD RefMethod = Fcb->DispatchTable->Reference;

	if (RefMethod)
		RefMethod(Fcb);
}

void IoDereferenceFcb(PFCB Fcb)
{
	IO_DEREFERENCE_METHOD DerefMethod = Fcb->DispatchTable->Dereference;

	if (DerefMethod)
		DerefMethod(Fcb);
}

// Checks if this file is seekable.
bool IoIsSeekable(PFCB Fcb)
{
	IO_SEEKABLE_METHOD Seekable = Fcb->DispatchTable->Seekable;

	if (!Seekable)
		return false;

	return Seekable(Fcb);
}

bool IoIsMappableFileType(uint32_t FileType)
{
	return FileType == FILE_TYPE_FILE ||
		FileType == FILE_TYPE_BLOCK_DEVICE ||
		FileType == FILE_TYPE_CHARACTER_DEVICE;
}

bool IoIsReadWritableFileType(uint32_t FileType)
{
	return IoIsMappableFileType(FileType) ||
		FileType == FILE_TYPE_PIPE ||
		FileType == FILE_TYPE_SOCKET;
}
