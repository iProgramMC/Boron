/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	io/fcb.h

Abstract:
	This header defines the I/O manager's part of the
	File Control Block structure.  The I/O manager takes
	a relatively hands-off approach to file control, as
	can be seen by the relatively few fields its FCB
	struct features.  Control over management is instead
	surrendered to the File System Driver (FSD).

Author:
	iProgramInCpp - 22 June 2024
***/
#pragma once

#include "ccinfo.h"

typedef struct _FCB
{
	PIO_DISPATCH_TABLE DispatchTable;

	EX_RW_LOCK RwLock;

	IO_CACHE_INFO CacheInfo;

	// Unique file system identification, that won't be accessed by the OS except for
	// checking if two FCBs belong to the same file system.
	void* UniqueFSID;

	// FILE_TYPE
	uint8_t FileType;
	uint8_t BlockSizeLog; // Log of the block size (block size is 1 << BlockSizeLog)
	uint16_t Spare0;
	uint32_t Flags;

#ifdef DEBUG
	const char* SourceFileName;
	int SourceLineNumber;
#endif

	// Valid only for files and block devices.  Otherwise it's zero.
	//
	// The file length is always *modified* with the rwlock acquired as
	// exclusive, but it can be read outside of it.
	__attribute__((aligned(8)))
	volatile uint64_t FileLength;

	// FSD specific extension.  When the FCB is initialized, the
	// size of this extension may be specified.
	size_t ExtensionSize;
	char Extension[];
}
FCB, *PFCB;

// Allocates an FCB.
#ifdef DEBUG

PFCB IoAllocateFcbDebug(
	void* UniqueFSID,
	PIO_DISPATCH_TABLE DispatchTable,
	size_t ExtensionSize,
	bool NonPaged,
	const char* SourceFileName,
	int SourceLineNumber
);

#define IoAllocateFcb(UniqueFSID, DispatchTable, ExtensionSize, NonPaged) IoAllocateFcbDebug(\
	UniqueFSID,    \
	DispatchTable, \
	ExtensionSize, \
	NonPaged,      \
	__FILE__,      \
	__LINE__       \
)

#else

PFCB IoAllocateFcb(
	void* UniqueFSID,
	PIO_DISPATCH_TABLE DispatchTable,
	size_t ExtensionSize,
	bool NonPaged
);

#endif

// Frees an FCB.
void IoFreeFcb(PFCB Fcb);

// References an FCB.
//
// This calls its Reference function.  The Boron executive does not store the
// reference count of an FCB.
//
// The FCB's reference count is incremented when:
// - This function is called
// - LookupDir is called on a directory FCB, returning an FCB with a reference count biased by one
void IoReferenceFcb(PFCB Fcb);

// Dereferences an FCB.
//
// This calls its Dereference function.  The Boron executive does not store the
// reference count of an FCB.
void IoDereferenceFcb(PFCB Fcb);

// TODO: Maybe the waits should be alertable?
// Locks an FCB exclusive.
static ALWAYS_INLINE inline BSTATUS IoLockFcbExclusive(PFCB Fcb)
{
	return ExAcquireExclusiveRwLock(&Fcb->RwLock, false, false);
}

// Locks an FCB shared.
static ALWAYS_INLINE inline BSTATUS IoLockFcbShared(PFCB Fcb)
{
	return ExAcquireSharedRwLock(&Fcb->RwLock, false, false, false);
}

// Unlocks an FCB.
static ALWAYS_INLINE inline void IoUnlockFcb(PFCB Fcb)
{
	ExReleaseRwLock(&Fcb->RwLock);
}

// Demotes an FCB's lock mode to shared.
static ALWAYS_INLINE inline void IoDemoteToSharedFcb(PFCB Fcb)
{
	ExDemoteToSharedRwLock(&Fcb->RwLock);
}

// Checks if this FCB is directly mappable.
static ALWAYS_INLINE inline bool IoIsDirectlyMappable(PFCB Fcb)
{
	return Fcb->DispatchTable->Flags & DISPATCH_FLAG_DIRECTLY_MAPPABLE;
}

// Checks if this FCB is seekable.
bool IoIsSeekable(PFCB Fcb);

// Checks if this file type can be memory mapped (directories, symbolic links,
// pipes and sockets cannot be memory mapped).  NOT a replacement for IoIsSeekable.
bool IoIsMappableFileType(uint32_t FileType);

// Checks if this file type can be arbitrarily read/written. (directories and
// symbolic links are not)
bool IoIsReadWritableFileType(uint32_t FileType);

// Set a page as modified within the FCB.
BSTATUS IoSetPageModifiedFcb(PFCB Fcb, uint64_t SectionOffset);
