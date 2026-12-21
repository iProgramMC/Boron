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

// NOTE: This does NOT set the deletion date on the inode. It only
BSTATUS Ext2FreeInodeNumber(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t InodeNumber,
	bool IsDirectory
)
{
	BSTATUS Status;
	EXT2_BLOCK_GROUP_DESCRIPTOR Descriptor;
	IO_STATUS_BLOCK IoStatusBlock;
	uint32_t Buffer = 0;

	// First, get the block group this inode is a part of.
	uint32_t BlockGroupIndex, IndexInBlockGroup;
	BlockGroupIndex = Ext2GetBlockGroupForInode(FileSystem, InodeNumber, &IndexInBlockGroup);

	ExAcquireFastMutex(&FileSystem->BlockAllocationMutex, false);

	// Read the block group descriptor.
	Status = Ext2ReadBlockGroupDescriptor(
		FileSystem,
		BlockGroupIndex,
		&Descriptor
	);

	if (FAILED(Status))
	{
		DbgPrint("Ext2FreeInodeNumber: Cannot read block descriptor: %s", RtlGetStatusString(Status));
		ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
		return Status;
	}

	uint32_t IntegerIndex, BitIndex;
	IntegerIndex = IndexInBlockGroup / 32;
	BitIndex = IndexInBlockGroup % 32;

	uint64_t Address = (uint64_t) Descriptor.InodeBitmapBlockId * FileSystem->BlockSize;
	Address += sizeof(uint32_t) * IntegerIndex;

	Status = CcReadFileCopy(
		FileSystem->File,
		Address,
		&Buffer,
		sizeof (Buffer),
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
		DbgPrint("Ext2FreeInodeNumber: Cannot read inode bitmap: %s", RtlGetStatusString(Status));
		ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
		return Status;
	}

	// TODO: Big-endian support here.
	uint32_t OldBuffer = Buffer;
	Buffer &= ~(1U << BitIndex);

	if (Buffer == OldBuffer)
	{
		DbgPrint("Ext2FreeInodeNumber: Inode %u already free.", InodeNumber);
		ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
		return STATUS_UNIMPLEMENTED;
	}

	Status = CcWriteFileCopy(
		FileSystem->File,
		Address,
		&Buffer,
		sizeof (Buffer),
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
		DbgPrint("Ext2FreeInodeNumber: Cannot read inode bitmap: %s", RtlGetStatusString(Status));
		ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
		return Status;
	}

	if (IsDirectory)
	{
		if (Descriptor.DirectoryCount == 0) {
			DbgPrint(
				"Ext2FreeInodeNumber: File system is likely corrupted, directory count is 0 "
				"but we are freeing a directory inode."
			);
		}
		else {
			Descriptor.DirectoryCount--;
		}
	}

	if (Descriptor.FreeInodeCount == 0xFFFF) {
		DbgPrint(
			"Ext2FreeInodeNumber: File system is likely corrupted, free inode count is 65535 "
			"and we are trying to free an inode."
		);
	}
	else {
		Descriptor.FreeInodeCount++;
	}

	Status = Ext2WriteBlockGroupDescriptor(
		FileSystem,
		BlockGroupIndex,
		&Descriptor
	);

	if (FAILED(Status))
	{
		// Attempt to roll back.
		BSTATUS Status2;
		Status2 = CcWriteFileCopy(
			FileSystem->File,
			Address,
			&OldBuffer,
			sizeof (OldBuffer),
			&IoStatusBlock
		);

		if (FAILED(Status2)) {
			DbgPrint("Ext2FreeInodeNumber failed: %s", RtlGetStatusString(Status));
			DbgPrint("Ext2FreeInodeNumber: When trying to rollback, the write failed: %s", RtlGetStatusString(Status));
			DbgPrint("This will likely mean mismatched metadata, so run e2fsck.");
		}

		ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
		return Status;
	}

	Ext2ModifyFreeInodesSuperBlock(FileSystem, false);

	ExReleaseFastMutex(&FileSystem->BlockAllocationMutex);
	return STATUS_SUCCESS;
}
