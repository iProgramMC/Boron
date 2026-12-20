/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	inode.h

Abstract:
	This header defines helpers for inode manipulation functions.

Author:
	iProgramInCpp - 9 November 2026
***/
#pragma once

// Prepare the extension.
#define PREP_EXT PEXT2_FCB_EXT Ext = EXT(Fcb)

#define RECLAIM_INCREMENT 1

#define AcquireInodeTreeMutex(fs) ExAcquireFastMutex(&(fs)->InodeTreeMutex, false)
#define ReleaseInodeTreeMutex(fs) ExReleaseFastMutex(&(fs)->InodeTreeMutex)

#define AcquireBlockRwlockShared(in)    ExAcquireSharedRwLock(&(in)->BlockRwlock, false, false, false)
#define AcquireBlockRwlockExclusive(in) ExAcquireExclusiveRwLock(&(in)->BlockRwlock, false, false)
#define DemoteBlockRwlockToShared(in)   ExDemoteToSharedRwLock(&(in)->BlockRwlock)
#define ReleaseBlockRwlock(in) ExReleaseRwLock(&(in)->BlockRwlock)

#define IOSB_STATUS(iosb, stat) (iosb->Status = stat)

FORCE_INLINE uint64_t Ext2FileSize(PFCB Fcb)
{
	PREP_EXT;

	if (!Ext->OwnerFS) {
		DbgPrint("Fcb %p has null ownerfs?  Refcount is %d", Fcb, Ext->ReferenceCount);
		ASSERT(false);
	}
	if (Ext->OwnerFS->SuperBlock.Version == 0)
		return Ext->Inode.Size;
	else
		return Ext->Inode.Size | ((uint64_t) Ext->Inode.SizeUpper << 32);
}

BSTATUS Ext2FindOnDiskBlock(PFCB Fcb, uint32_t BlockIndex, uint32_t* OnDiskBlockOut, bool AllocateIfNeeded, bool* AllocatedBlock);

int Ext2TypeIndicatorToFileType(uint8_t TypeIndicator);

int Ext2InodeModeToFileType(uint16_t Mode);

uint8_t Ext2FileTypeToTypeIndicator(uint32_t FileType);

uint16_t Ext2FileTypeToInodeMode(uint32_t FileType);

BSTATUS Ext2AllocateInode(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t BlockGroupHint,
	uint32_t* OutInodeNumber,
	bool IsDirectory
);

void Ext2UpdateBlockCountAfterAllocation(PFCB Fcb, uint32_t BlockCountToAdd);

uint32_t Ext2GetBlockGroupForInode(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t InodeIndex,
	uint32_t* OutIndexInGroup
);

BSTATUS Ext2FreeInodeNumber(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t InodeNumber,
	bool IsDirectory
);
