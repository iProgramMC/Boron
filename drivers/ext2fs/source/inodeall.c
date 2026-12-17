/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	inode.c

Abstract:
	This module manages Ext2 inode allocation.

Author:
	iProgramInCpp - 4 December 2026
***/
#include "ext2.h"
#include "inode.h"

static uint32_t Ext2pGetFirstInodeInGroup(PEXT2_FILE_SYSTEM FileSystem, uint32_t BlockGroupIndex)
{
	return BlockGroupIndex * FileSystem->SuperBlock.InodesPerGroup + 1;
}

BSTATUS Ext2pAllocateInodeInsideBlockGroup(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t BlockGroupIndex,
	uint32_t* OutInodeNumber,
	bool IsDirectory
)
{
	BSTATUS Status;
	EXT2_BLOCK_GROUP_DESCRIPTOR Descriptor;
	IO_STATUS_BLOCK IoStatusBlock;

	// Read the block group descriptor.
	Status = Ext2ReadBlockGroupDescriptor(
		FileSystem,
		BlockGroupIndex,
		&Descriptor
	);

	if (FAILED(Status))
	{
		DbgPrint("%s: Failed to read block group descriptor: %s", __func__, RtlGetStatusString(Status));
		return Status;
	}

	if (Descriptor.FreeInodeCount == 0)
	{
		// No space, as far as we can tell.
		return STATUS_INSUFFICIENT_SPACE;
	}

	*OutInodeNumber = 0;

	ExAcquireFastMutex(&FileSystem->TempBlockSizeBufferMutex, false);

	uint64_t InodeBitmapAddress = (uint64_t) FileSystem->BlockSize * Descriptor.InodeBitmapBlockId;
	Status = CcReadFileMdl(
		FileSystem->File,
		InodeBitmapAddress,
		FileSystem->TempBlockSizeBufferMdl,
		0, // MdlOffset
		FileSystem->BlockSize,
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
		DbgPrint("%s: Failed to read block bitmap: %s", __func__, RtlGetStatusString(Status));
		ExReleaseFastMutex(&FileSystem->TempBlockSizeBufferMutex);
		return Status;
	}

	uint32_t InodesInThisBitmap = FileSystem->BlockSize * 8;
	if (BlockGroupIndex == FileSystem->BlockGroupCount - 1)
	{
		// The last block is a special case.
		uint32_t FirstInGroup = Ext2pGetFirstInodeInGroup(FileSystem, BlockGroupIndex);
		InodesInThisBitmap = FileSystem->SuperBlock.InodeCount - FirstInGroup;

		if (InodesInThisBitmap >= FileSystem->SuperBlock.InodesPerGroup)
			InodesInThisBitmap = FileSystem->SuperBlock.InodesPerGroup;
	}

	uint64_t* Bitmap = FileSystem->TempBlockSizeBuffer;
	bool WriteBack = false;
	uint32_t AllocatedInodeIndex = 0;

	for (uint32_t InodeIndex = 0; InodeIndex < InodesInThisBitmap; InodeIndex += 64)
	{
		uint32_t InodeIndexEnd = InodeIndex + 64;
		if (InodeIndexEnd >= InodesInThisBitmap)
			InodeIndexEnd = InodesInThisBitmap;

		uint32_t BitsToCount = InodeIndexEnd - InodeIndex;
		uint32_t BitmapIndex = InodeIndex / 64;
		uint64_t Bits = Bitmap[BitmapIndex];

		// TODO: For big-endian, perform byteswap here...
		// (The bitmap operation may not fail, but this will return the wrong block index.)
		for (uint32_t i = 0; i < BitsToCount; i++)
		{
			if ((Bits >> i) & 1)
			{
				continue;
			}

			// Free inode!
			Bits |= 1ULL << i;
			AllocatedInodeIndex = InodeIndex + i;
			WriteBack = true;
			break;
		}

		if (WriteBack)
		{
			// TODO: For big endian... and here.
			Bitmap[BitmapIndex] = Bits;
			break;
		}
	}

	if (WriteBack)
	{
		// Write the modified bitmap back to the cache.
		Status = CcWriteFileMdl(
			FileSystem->File,
			InodeBitmapAddress,
			FileSystem->TempBlockSizeBufferMdl,
			0, // MdlOffset
			FileSystem->BlockSize,
			&IoStatusBlock
		);

		if (FAILED(Status))
		{
			DbgPrint("%s: Failed to write block bitmap: %s", __func__, RtlGetStatusString(Status));
			ExReleaseFastMutex(&FileSystem->TempBlockSizeBufferMutex);
			return Status;
		}
	}

	ExReleaseFastMutex(&FileSystem->TempBlockSizeBufferMutex);

	if (!WriteBack)
	{
		// Did not allocate an inode.
		return STATUS_INSUFFICIENT_SPACE;
	}

	// Allocated an inode, decrement from the inode count and from the descriptors.
	Ext2ModifyFreeInodesSuperBlock(FileSystem, true);

	Descriptor.FreeInodeCount--;

	if (IsDirectory)
	{
		ASSERT(Descriptor.DirectoryCount != 0xFFFF);
		Descriptor.DirectoryCount++;
	}

	Status = Ext2WriteBlockGroupDescriptor(
		FileSystem,
		BlockGroupIndex,
		&Descriptor
	);

	if (FAILED(Status))
	{
		// TODO: What are we even supposed to do in this situation?
		DbgPrint(
			"Ext2: ERROR: Cannot write back the modified block group descriptor. %s",
			RtlGetStatusString(Status)
		);
	}

	*OutInodeNumber = AllocatedInodeIndex + 1;
	return STATUS_SUCCESS;
}

BSTATUS Ext2AllocateInode(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t BlockGroupHint,
	uint32_t* OutInodeNumber,
	bool IsDirectory
)
{
	uint32_t BlockGroupCount = FileSystem->BlockGroupCount;
	if (BlockGroupHint >= BlockGroupCount) {
		// Unspecified or badly specified hint.
		BlockGroupHint = 0;
	}

	ExAcquireFastMutex(&FileSystem->BlockAllocationMutex, false);

	int Hits = 0;
	for (uint32_t BlockGroup = BlockGroupHint; BlockGroup != BlockGroupHint || (Hits++) == 0; )
	{
		BSTATUS Status = Ext2pAllocateInodeInsideBlockGroup(
			FileSystem,
			BlockGroup,
			OutInodeNumber,
			IsDirectory
		);

		if (SUCCEEDED(Status)) {
			ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
			return Status;
		}

		DbgPrint("Allocating from BG %u failed, trying next one", BlockGroup);
		BlockGroup++;
		if (BlockGroup >= BlockGroupCount) {
			BlockGroup = 0;
		}
	}

	ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
	return STATUS_INSUFFICIENT_SPACE;
}
