/***
	The Boron Operating System
	Copyright (C) 2025-2026 iProgramInCpp

Module name:
	inode.c

Abstract:
	This module manages Ext2 inode instances through FCBs.

Author:
	iProgramInCpp - 21 June 2025
***/
#include "ext2.h"
#include "inode.h"

uint32_t Ext2GetBlockGroupForInode(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t InodeIndex,
	uint32_t* OutIndexInGroup
)
{
	ASSERT(InodeIndex != 0 && "Block 0 is not a valid inode number.");

	InodeIndex--;

	uint32_t InodesPerGroup = FileSystem->SuperBlock.InodesPerGroup;
	*OutIndexInGroup = InodeIndex % InodesPerGroup;
	return InodeIndex / InodesPerGroup;
}

int Ext2TypeIndicatorToFileType(uint8_t TypeIndicator)
{
	switch (TypeIndicator)
	{
		case EXT2_FT_REG_FILE:
			return FILE_TYPE_FILE;
		case EXT2_FT_DIR:
			return FILE_TYPE_DIRECTORY;
		case EXT2_FT_SYMLINK:
			return FILE_TYPE_SYMBOLIC_LINK;
		case EXT2_FT_CHRDEV:
			return FILE_TYPE_CHARACTER_DEVICE;
		case EXT2_FT_BLKDEV:
			return FILE_TYPE_BLOCK_DEVICE;
		case EXT2_FT_FIFO:
			return FILE_TYPE_PIPE;
		case EXT2_FT_SOCK:
			return FILE_TYPE_SOCKET;
		default:
			return FILE_TYPE_UNKNOWN;
	}
}

int Ext2InodeModeToFileType(uint16_t Mode)
{
	switch (Mode & EXT2_S_IFMSK)
	{
		case EXT2_S_IFREG:
			return FILE_TYPE_FILE;
		case EXT2_S_IFDIR:
			return FILE_TYPE_DIRECTORY;
		case EXT2_S_IFLNK:
			return FILE_TYPE_SYMBOLIC_LINK;
		case EXT2_S_IFCHR:
			return FILE_TYPE_CHARACTER_DEVICE;
		case EXT2_S_IFBLK:
			return FILE_TYPE_BLOCK_DEVICE;
		case EXT2_S_IFIFO:
			return FILE_TYPE_PIPE;
		case EXT2_S_IFSOCK:
			return FILE_TYPE_SOCKET;
		default:
			return FILE_TYPE_UNKNOWN;
	}
}

uint8_t Ext2FileTypeToTypeIndicator(uint32_t FileType)
{
	switch (FileType)
	{
		case FILE_TYPE_FILE:
			return EXT2_FT_REG_FILE;
		case FILE_TYPE_DIRECTORY:
			return EXT2_FT_DIR;
		case FILE_TYPE_SYMBOLIC_LINK:
			return EXT2_FT_SYMLINK;
		case FILE_TYPE_CHARACTER_DEVICE:
			return EXT2_FT_CHRDEV;
		case FILE_TYPE_BLOCK_DEVICE:
			return EXT2_FT_BLKDEV;
		case FILE_TYPE_PIPE:
			return EXT2_FT_FIFO;
		case FILE_TYPE_SOCKET:
			return EXT2_FT_SOCK;
		default:
			return 0;
	}
}

// This only provides the "type" field of the "inode mode", not permission flags.
uint16_t Ext2FileTypeToInodeMode(uint32_t FileType)
{
	switch (FileType)
	{
		case FILE_TYPE_FILE:
			return EXT2_S_IFREG;
		case FILE_TYPE_DIRECTORY:
			return EXT2_S_IFDIR;
		case FILE_TYPE_SYMBOLIC_LINK:
			return EXT2_S_IFLNK;
		case FILE_TYPE_CHARACTER_DEVICE:
			return EXT2_S_IFCHR;
		case FILE_TYPE_BLOCK_DEVICE:
			return EXT2_S_IFBLK;
		case FILE_TYPE_PIPE:
			return EXT2_S_IFIFO;
		case FILE_TYPE_SOCKET:
			return EXT2_S_IFSOCK;
		default:
			return 0; // Unknown
	}
}

PFCB Ext2CreateFcb(PEXT2_FILE_SYSTEM FileSystem, uint32_t InodeNumber)
{
	PFCB Fcb = IoAllocateFcb(FileSystem, &Ext2DispatchTable, sizeof(EXT2_FCB_EXT), false);
	if (!Fcb)
		return Fcb;

	PREP_EXT;
	Ext->InodeNumber = InodeNumber;
	Ext->ReferenceCount = 1;
	Ext->OwnerFS = FileSystem;
	Ext->InodeTreeEntry.Key = InodeNumber;
	Ext->InodeDataIsDirty = false;
	ObReferenceObjectByPointer(FileSystem);
	ExInitializeRwLock(&Ext->BlockRwlock);
	ExInitializeFastMutex(&Ext->InodeDataMutex);

	return Fcb;
}

void Ext2FreeInode(PFCB Fcb)
{
	PREP_EXT;
	if (!Ext->OwnerFS)
	{
		DbgPrint("Ext2FreeInode: No file system setup!? Something's going on");
		ExDeinitializeRwLock(&Ext->BlockRwlock);
		IoFreeFcb(Fcb);
		return;
	}

	PEXT2_FILE_SYSTEM FileSystem = Ext->OwnerFS;

	bool RemoveFromInodeCache = true;

	// sorry, I couldn't yet find a better way to signal this
	bool FreeInode = false, RetainInode = false;

	// TODO: Don't trash inodes right away, keep them around as a cache,
	// which can be trimmed if the system runs out of memory.

	// Note: Keep the inode tree locked so that we can do an atomic "check if link count is zero"
	// check.
	AcquireInodeTreeMutex(FileSystem);

	// NOTE: As of now, nobody can grab a reference to this inode again, since we own the inode
	// tree lock.  Including for the purposes of raising the lock count.  (I hope)
	if (Ext->Inode.LinkCount == 0)
	{
		// Link count is zero.  This means we need to send the inode to the reclamation thread.
		DbgPrint("Ext2FreeInode: Inode %u reached a link count of zero!", Ext->InodeNumber);

		Ext->InodeDataIsDirty = true;
		Ext->Inode.DeleteTime = Ext2GetCurrentTime();

		ASSERT(!Ext->AddedToDeletionList && "Deleting a node twice!?");
		Ext->AddedToDeletionList = true;
		InsertTailList(&FileSystem->DeletionListHead, &Ext->DeletionListEntry);

		KeReleaseSemaphore(&FileSystem->DeletionListSemaphore, 1, RECLAIM_INCREMENT);

		RemoveFromInodeCache = true;
		RetainInode = true;
	}

	if (RemoveFromInodeCache)
	{
		// Remove it from the inode tree if it was added.
		if (Ext->AddedToInodeTree)
		{
			Ext->AddedToInodeTree = false;
			FreeInode = true;
			RemoveItemRbTree(&FileSystem->InodeTree, &Ext->InodeTreeEntry);
		}
	}

	ReleaseInodeTreeMutex(FileSystem);

	if (FreeInode && !RetainInode)
	{
		DbgPrint("Ext2FreeInode: %p", Fcb);
		ObDereferenceObject(FileSystem);
		Ext->OwnerFS = NULL;
		ExDeinitializeRwLock(&Ext->BlockRwlock);
		IoFreeFcb(Fcb);
	}
}

void Ext2ReferenceInode(PFCB Fcb)
{
	PREP_EXT;
	AtAddFetch(Ext->ReferenceCount, 1);

	ASSERT(!Ext->AddedToDeletionList && "How did you recover THIS FCB?");
}

void Ext2CreateObject(PFCB Fcb, UNUSED PFILE_OBJECT FileObject)
{
	//Ext2ReferenceInode(Fcb);

	// TODO: we don't need to do this now do we?  We already call Reference after
	// CreateObject.
	(void) Fcb;
}

void Ext2DereferenceInode(PFCB Fcb)
{
	PREP_EXT;

	ExAcquireFastMutex(&Ext->InodeDataMutex, false);
	if (Ext->Inode.LinkCount == 0)
	{
		// Flush system file views; the reference count will drop to 0 if there aren't any
		// processes that hold references to this FCB.
		CcPurgeViewsForFile(Fcb);
	}

	uintptr_t Value = AtAddFetch(Ext->ReferenceCount, -1);
	ExReleaseFastMutex(&Ext->InodeDataMutex);

	if (Value == 0)
	{
		// TODO: Freshly dereferenced, add it to the to-be-reclaimed list.
		Ext2FreeInode(Fcb);
	}
}

void Ext2AddLinkToInode(PFCB Fcb)
{
	PREP_EXT;

	ExAcquireFastMutex(&Ext->InodeDataMutex, false);
	Ext->InodeDataIsDirty = true;
	Ext->Inode.LinkCount++;
	ExReleaseFastMutex(&Ext->InodeDataMutex);
}

void Ext2RemoveLinkForInode(PFCB Fcb)
{
	PREP_EXT;

	ExAcquireFastMutex(&Ext->InodeDataMutex, false);

	ASSERT(Ext->Inode.LinkCount > 0 && "Why is the link count already 0?");
	if (Ext->Inode.LinkCount == 0) {
		ExReleaseFastMutex(&Ext->InodeDataMutex);
		return;
	}

	ASSERT(Ext->Inode.LinkCount != 0);
	Ext->InodeDataIsDirty = true;
	Ext->Inode.LinkCount--;

	ExReleaseFastMutex(&Ext->InodeDataMutex);
}

BSTATUS Ext2ReadInode(PEXT2_FILE_SYSTEM FileSystem, PFCB Fcb)
{
	EXT2_BLOCK_GROUP_DESCRIPTOR Descriptor;
	BSTATUS Status;
	PREP_EXT;

	if (Ext->InodeNumber == 0)
		return STATUS_INVALID_PARAMETER;

	uint32_t InodeNo = Ext->InodeNumber - 1;

	// Determine which block group this inode belongs to.
	uint32_t InodesPerGroup = FileSystem->SuperBlock.InodesPerGroup;
	uint32_t BlockGroup = InodeNo / InodesPerGroup;

	Status = Ext2ReadBlockGroupDescriptor(FileSystem, BlockGroup, &Descriptor);
	if (FAILED(Status))
		return Status;

	// Get the block group's inode table address and the
	// inode's index within that block group table.
	uint32_t InodeTableAddr  = Descriptor.InodeTableBlockId;
	uint32_t InodeTableIndex = InodeNo % InodesPerGroup;

	// And finally, read.
	IO_STATUS_BLOCK IoStatusBlock;
	uint64_t Address = BLOCK_ADDRESS(InodeTableAddr, FileSystem) + InodeTableIndex * FileSystem->InodeSize;
	Status = CcReadFileCopy(
		FileSystem->File,
		Address,
		&Ext->Inode,
		sizeof(EXT2_INODE),
		&IoStatusBlock
	);
	if (FAILED(Status))
		return Status;

	// Now, fill in this FCB's data:
	Fcb->FileType = Ext2InodeModeToFileType(Ext->Inode.Mode);
	Fcb->FileLength = Ext2FileSize(Fcb);
	Ext->InodeWritebackAddress = Address;

	// By default, this will be the first block within the block group.
	// But if there are any entries within the direct block mapping, use those instead.
	//
	// It actually uses the block bitmap's block ID as a hint, but this should be fine,
	// as long as BlockBitmapBlockId is marked as allocated.
	Ext->LastAllocatedBlockNumber = Descriptor.BlockBitmapBlockId;
	for (int i = 0; i < 15; i++)
	{
		if (Ext->Inode.BlockPointers[i] != 0 &&
			Ext->Inode.BlockPointers[i] > Ext->LastAllocatedBlockNumber) {
			Ext->LastAllocatedBlockNumber = Ext->Inode.BlockPointers[i];
		}
	}

	return STATUS_SUCCESS;
}

BSTATUS Ext2pOpenInode(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t InodeNumber,
	PFCB* OutFcb,
	bool ReadFromDisk
)
{
	// Check if it exists in the file system at all.
	if (InodeNumber >= FileSystem->SuperBlock.InodeCount)
		return STATUS_INVALID_PARAMETER;

	PRBTREE_ENTRY Entry = NULL;
	PFCB Fcb = NULL;
	BSTATUS Status = STATUS_INVALID_PARAMETER;

	// Check if it exists within the tree.
	AcquireInodeTreeMutex(FileSystem);

Retry:
	Entry = LookUpItemRbTree(&FileSystem->InodeTree, InodeNumber);
	if (Entry)
	{
		// Get the FCB and reference it.
		Fcb = FCB(CONTAINING_RECORD(Entry, EXT2_FCB_EXT, InodeTreeEntry));
		Ext2ReferenceInode(Fcb);
	}

	ReleaseInodeTreeMutex(FileSystem);

	if (Fcb)
	{
		*OutFcb = Fcb;
		return STATUS_SUCCESS;
	}

	// The FCB doesn't exist.  Therefore we need to load it in.
	Fcb = Ext2CreateFcb(FileSystem, InodeNumber);
	if (!Fcb)
		return STATUS_INSUFFICIENT_MEMORY;

	// Now read, if needed
	if (ReadFromDisk)
	{
		Status = Ext2ReadInode(FileSystem, Fcb);
		if (FAILED(Status))
		{
			Ext2DereferenceInode(Fcb);
			return Status;
		}
	}
	else
	{
		PREP_EXT;

		EXT2_BLOCK_GROUP_DESCRIPTOR Descriptor;
		memset(&Ext->Inode, 0, sizeof Ext->Inode);

		// Properties will be set by the caller ...
		// However, we will need to calculate the write-back address.

		// Determine which block group this inode belongs to.
		uint32_t BlockGroup, InodeTableIndex;
		BlockGroup = Ext2GetBlockGroupForInode(FileSystem, InodeNumber, &InodeTableIndex);

		Status = Ext2ReadBlockGroupDescriptor(FileSystem, BlockGroup, &Descriptor);
		if (FAILED(Status))
			return Status;

		// Get the block group's inode table address and the
		// inode's index within that block group table.
		uint32_t InodeTableAddr  = Descriptor.InodeTableBlockId;

		// And finally, actually calculate the address.
		uint64_t Address = BLOCK_ADDRESS(InodeTableAddr, FileSystem) + InodeTableIndex * FileSystem->InodeSize;

		Ext->InodeWritebackAddress = Address;
	}

	// The inode has been read, let's add it to the tree.
	AcquireInodeTreeMutex(FileSystem);

	bool Inserted = InsertItemRbTree(&FileSystem->InodeTree, &EXT(Fcb)->InodeTreeEntry);

	if (!Inserted)
	{
		// Then chances are it's already loaded.
		Ext2FreeInode(Fcb);
		Fcb = NULL;
		goto Retry;
	}

	EXT(Fcb)->AddedToInodeTree = true;

	ReleaseInodeTreeMutex(FileSystem);

	*OutFcb = Fcb;
	return STATUS_SUCCESS;
}

BSTATUS Ext2OpenInode(PEXT2_FILE_SYSTEM FileSystem, uint32_t InodeNumber, PFCB* OutFcb)
{
	return Ext2pOpenInode(
		FileSystem,
		InodeNumber,
		OutFcb,
		true     // ReadFromDisk
	);
}

void Ext2UpdateBlockCountAfterAllocation(PFCB Fcb, uint32_t BlockCountToAdd)
{
	PREP_EXT;
	ExAcquireFastMutex(&Ext->InodeDataMutex, false);

	Ext->Inode.BlockCount += BlockCountToAdd * (Ext->OwnerFS->BlockSize / EXT2_DISK_BLOCK_SIZE);

	ExReleaseFastMutex(&Ext->InodeDataMutex);
}

static BSTATUS Ext2pEnsureBlockIsAllocated(
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t* LastBlockHint,
	uint32_t* EntryToEnsure,
	bool* OutAllocatedABlock,
	bool* OutAllocatedABlock2,
	PFAST_MUTEX InodeDataMutex
)
{
	BSTATUS Status;
	if (*EntryToEnsure != 0)
		return STATUS_SUCCESS;

	if (InodeDataMutex) {
		ExAcquireFastMutex(InodeDataMutex, false);
	}

	if (*EntryToEnsure != 0)
	{
		if (InodeDataMutex) {
			ExReleaseFastMutex(InodeDataMutex);
		}
		return STATUS_SUCCESS;
	}

	size_t BlockCount = 0;
	Status = Ext2AllocateBlocks(
		FileSystem,
		*LastBlockHint,
		1,             // BlockCount
		EntryToEnsure, // OutBlockStart
		&BlockCount    // OutBlockCount
	);

	if (FAILED(Status)) {
		DbgPrint("Ext2: failed to allocate block: %s", RtlGetStatusString(Status));
		if (InodeDataMutex) {
			ExReleaseFastMutex(InodeDataMutex);
		}
		return Status;
	}

	*LastBlockHint = *EntryToEnsure;

	if (OutAllocatedABlock)
		*OutAllocatedABlock = true;

	if (OutAllocatedABlock2)
		*OutAllocatedABlock2 = true;

	if (InodeDataMutex) {
		ExReleaseFastMutex(InodeDataMutex);
	}

	ASSERT(BlockCount == 1);

	return STATUS_SUCCESS;
}

// Note: Level == 0 corresponds to singly indirect, and Level == 2 corresponds to triply indirect.
static BSTATUS Ext2pFindOnDiskBlockIndirect(
	PFCB Fcb,
	PEXT2_FILE_SYSTEM FileSystem,
	uint32_t BlockIndex,
	uint32_t* IndirectBlockPointer,
	uint32_t* OnDiskBlockOut,
	bool AllocateIfNeeded,
	bool* OutAllocatedBlock,
	int Level
)
{
	BSTATUS Status;
	IO_STATUS_BLOCK IoStatusBlock;
	PREP_EXT;

	ASSERT(Level >= 0 && Level <= 2 && "Invalid level");

	uintptr_t AddrsPerBlock = FileSystem->BlockSize / sizeof(uint32_t);

	if (!(*IndirectBlockPointer))
	{
		if (!AllocateIfNeeded) {
			*OnDiskBlockOut = 0;
			return STATUS_SUCCESS;
		}

		Status = Ext2pEnsureBlockIsAllocated(
			FileSystem,
			&Ext->LastAllocatedBlockNumber,
			IndirectBlockPointer,
			OutAllocatedBlock,
			&Ext->InodeDataIsDirty,
			&Ext->InodeDataMutex
		);

		if (FAILED(Status)) {
			return Status;
		}

		Ext2UpdateBlockCountAfterAllocation(Fcb, 1);

		// Ensure the block is wiped to zero.
		Status = CcWriteFileMdl(
			FileSystem->File,
			BLOCK_ADDRESS(*IndirectBlockPointer, FileSystem),
			NULL,                  // Mdl
			0,                     // MdlOffset
			FileSystem->BlockSize, // ByteCount
			&IoStatusBlock
		);

		if (FAILED(Status)) {
			return Status;
		}
	}

	uint32_t BlockNumber = *IndirectBlockPointer;
	for (int i = 0; i <= Level; i++)
	{
		uint32_t Divisor = 1;
		for (int j = 0; j < Level - i; j++) {
			Divisor *= AddrsPerBlock;
		}

		uint32_t SubBlockIndex = BlockIndex / Divisor % AddrsPerBlock;

		// Read the block number.
		uint64_t Address = BLOCK_ADDRESS(BlockNumber, FileSystem);
		Status = CcReadFileCopy(
			FileSystem->File,
			Address + 4 * SubBlockIndex,
			&BlockNumber,
			sizeof(uint32_t),
			&IoStatusBlock
		);
		if (FAILED(Status)) {
			return Status;
		}

		if (!AllocateIfNeeded && BlockNumber == 0) {
			break;
		}

		if (BlockNumber != 0) {
			continue;
		}

		// It's zero, so allocate a new block and write it back.
		bool AllocatedABlock = false;
		Status = Ext2pEnsureBlockIsAllocated(
			FileSystem,
			&Ext->LastAllocatedBlockNumber,
			&BlockNumber,
			OutAllocatedBlock,
			&AllocatedABlock,
			NULL      // InodeDataMutex
		);

		if (FAILED(Status)) {
			return Status;
		}

		Ext2UpdateBlockCountAfterAllocation(Fcb, 1);

		// Ensure the block is wiped to zero.
		Status = CcWriteFileMdl(
			FileSystem->File,
			BLOCK_ADDRESS(BlockNumber, FileSystem),
			NULL,                  // Mdl
			0,                     // MdlOffset
			FileSystem->BlockSize, // ByteCount
			&IoStatusBlock
		);

		if (FAILED(Status)) {
			return Status;
		}

		Status = CcWriteFileCopy(
			FileSystem->File,
			Address + 4 * SubBlockIndex,
			&BlockNumber,
			sizeof(uint32_t),
			&IoStatusBlock
		);

		if (FAILED(Status)) {
			return Status;
		}
	}

	*OnDiskBlockOut = BlockNumber;
	return STATUS_SUCCESS;
}

//
// Finds an on-disk block number, by its offset within the file, and returns it.
//
// NOTE: The caller must lock the block rwlock of the inode:
// - shared, if AllocateIfNeeded is false
// - exclusive, if AllocateIfNeeded is true
//
// TODO: Use multiple block allocation for Ext2AllocateBlocks.
//
BSTATUS Ext2FindOnDiskBlock(
	PFCB Fcb,
	uint32_t BlockIndex,
	uint32_t* OnDiskBlockOut,
	bool AllocateIfNeeded,
	bool* OutAllocatedBlock
)
{
	BSTATUS Status;

	PREP_EXT;
	PEXT2_FILE_SYSTEM FileSystem = Ext->OwnerFS;

	uintptr_t AddrsPerBlock = FileSystem->BlockSize / sizeof(uint32_t);

	if (OutAllocatedBlock) {
		*OutAllocatedBlock = false;
	}

	if (BlockIndex < 12)
	{
		// Oh, easy, this is just the index within the block.
		if (AllocateIfNeeded)
		{
			Status = Ext2pEnsureBlockIsAllocated(
				FileSystem,
				&Ext->LastAllocatedBlockNumber,
				&Ext->Inode.DirectBlockPointer[BlockIndex],
				OutAllocatedBlock,
				&Ext->InodeDataIsDirty,
				&Ext->InodeDataMutex
			);

			if (*OutAllocatedBlock) {
				Ext2UpdateBlockCountAfterAllocation(Fcb, 1);
			}

			if (FAILED(Status)) {
				return Status;
			}
		}

		*OnDiskBlockOut = Ext->Inode.DirectBlockPointer[BlockIndex];
		return STATUS_SUCCESS;
	}

	BlockIndex -= 12;

	uint32_t MaxBlockIndex = AddrsPerBlock;
	for (int Level = 0; Level < 3; Level++)
	{
		if (BlockIndex >= MaxBlockIndex) {
			BlockIndex -= MaxBlockIndex;
			MaxBlockIndex *= AddrsPerBlock;
			continue;
		}

		uint32_t* IndirectBlockPointer = &Ext->Inode.BlockPointers[12 + Level];

		// This is the correct level.
		return Ext2pFindOnDiskBlockIndirect(
			Fcb,
			FileSystem,
			BlockIndex,
			IndirectBlockPointer,
			OnDiskBlockOut,
			AllocateIfNeeded,
			OutAllocatedBlock,
			Level
		);
	}

	// Can't go past this offset.
	if (AllocateIfNeeded) {
		return STATUS_INSUFFICIENT_SPACE;
	}
	else {
		DbgPrint("Ext2: Max possible file offset reached, what do we do here!?");
		return STATUS_END_OF_FILE;
	}
}

bool Ext2Seekable(UNUSED PFCB Fcb)
{
	return true;
}

static BSTATUS Ext2pFlushSuperBlock(PEXT2_FILE_SYSTEM FileSystem)
{
	BSTATUS Status;
	EXT2_SUPERBLOCK SuperBlock;

	IO_STATUS_BLOCK IoStatusBlock;
	if (!Ext2GetSuperBlockSnapshot(FileSystem, &SuperBlock, true, false))
	{
		// Clean superblock.
		return STATUS_SUCCESS;
	}

	Status = CcWriteFileCopy(
		FileSystem->File,
		1024,
		&SuperBlock,
		sizeof(EXT2_SUPERBLOCK),
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
		FileSystem->SuperBlockIsDirty = true;
	}

	return Status;
}

BSTATUS Ext2FlushMetadata(PFCB Fcb)
{
	BSTATUS Status = STATUS_SUCCESS;
	IO_STATUS_BLOCK IoStatusBlock;
	PREP_EXT;
	PEXT2_FILE_SYSTEM FileSystem = Ext->OwnerFS;

	EXT2_INODE InodeCopy;
	bool WritebackInodeCopy = false;

	if (FileSystem->ForceReadOnly)
	{
		return STATUS_SUCCESS;
	}

	// If this node's metadata is dirty, write it.
	ExAcquireFastMutex(&Ext->InodeDataMutex, false);

	if (Ext->InodeDataIsDirty)
	{
		memcpy(&InodeCopy, &Ext->Inode, sizeof(EXT2_INODE));
		Ext->InodeDataIsDirty = false;
		WritebackInodeCopy = true;
	}

	ExReleaseFastMutex(&Ext->InodeDataMutex);

	if (WritebackInodeCopy)
	{
		Status = CcWriteFileCopy(
			FileSystem->File,
			Ext->InodeWritebackAddress,
			&InodeCopy,
			sizeof(EXT2_INODE),
			&IoStatusBlock
		);

		if (FAILED(Status))
		{
			DbgPrint("Ext2: Cannot flush inode metadata to disk: %s", RtlGetStatusString(Status));
			return Status;
		}
	}

	// TODO: Flush the block mapping data to disk here? Too complicated for now,
	// so we'll hand it off to the disk cache instead.

	if (Fcb != FileSystem->RootInode)
		return Status;

	// We're the root inode.  There are some special semantics: a call to flush
	// the whole node leads to a complete synchronization for this file system.
	AcquireInodeTreeMutex(FileSystem);

	for (PRBTREE_ENTRY Entry = GetFirstEntryRbTree(&FileSystem->InodeTree);
		Entry != NULL;
		Entry = GetNextEntryRbTree(Entry))
	{
		PFCB ChildFcb = FCB(CONTAINING_RECORD(Entry, EXT2_FCB_EXT, InodeTreeEntry));
		if (ChildFcb == Fcb)
			continue;

		// NOTE: Ignoring status.
		(void) MmFlushFileCache(ChildFcb);
		(void) Ext2FlushMetadata(ChildFcb);
	}

	ReleaseInodeTreeMutex(FileSystem);

	Status = Ext2pFlushSuperBlock(FileSystem);
	if (FAILED(Status))
	{
		DbgPrint("Ext2: Could not flush super block: %s", RtlGetStatusString(Status));
		return Status;
	}

	// Call flush on the backing disk, too.
	return MmFlushFileCache(FileSystem->File->Fcb);
}

BSTATUS Ext2TouchFile(PFCB Fcb, bool IsWrite)
{
	// TODO
	DbgPrint("TODO: Ext2TouchFile(%p, %s)", Fcb, IsWrite ? "WRITE" : "READ");
	return STATUS_SUCCESS;
}

// Creates an inode with an optional size.
BSTATUS Ext2CreateInode(
	PEXT2_FILE_SYSTEM FileSystem,
	PFCB* OutFcb,
	uint64_t AllocationSize,
	uint32_t FileType,
	uint32_t BlockGroupHint,
	PFCB ParentIfDirectory
)
{
	BSTATUS Status;

	bool IsGoodOldRev = FileSystem->SuperBlock.Version == 0;
	void* BlockSizeBuffer = NULL;
	PMDL BlockSizeBufferMdl = NULL;
	if (FileType == FILE_TYPE_DIRECTORY)
	{
		BlockSizeBuffer = MmAllocatePool(POOL_PAGED, FileSystem->BlockSize);
		if (!BlockSizeBuffer)
		{
			DbgPrint("Ext2CreateInode: Cannot allocate memory for a temporary block-size buffer.");
			return STATUS_INSUFFICIENT_MEMORY;
		}

		Status = MmCreateMdl(
			&BlockSizeBufferMdl,
			(uintptr_t) BlockSizeBuffer,
			FileSystem->BlockSize,
			MODE_KERNEL,  // AccessMode
			true          // IsWrite
		);

		if (FAILED(Status))
		{
			MmFreePool(BlockSizeBuffer);
			return Status;
		}

		// Make sure the allocation size if at least one block, and aligned to a block boundary.
		if (AllocationSize < FileSystem->BlockSize)
		{
			AllocationSize = FileSystem->BlockSize;
		}

		if ((AllocationSize & (FileSystem->BlockSize - 1)) != 0)
		{
			AllocationSize = (AllocationSize + FileSystem->BlockSize - 1)
				& ~(FileSystem->BlockSize - 1);
		}
	}

	// First, make sure that the allocation size is valid.
	if (AllocationSize >= 0x100000000 && IsGoodOldRev)
	{
		DbgPrint("Ext2CreateInode: Cannot create a file > 4 GiB on version 0 ext2 partitions.");
		Status = STATUS_INSUFFICIENT_SPACE;

	ReturnCleanup:
		if (BlockSizeBuffer)
			MmFreePool(BlockSizeBuffer);
		if (BlockSizeBufferMdl)
			MmFreeMdl(BlockSizeBufferMdl);

		return Status;
	}

	// Try to allocate an inode.
	uint32_t InodeNumber = 0;
	Status = Ext2AllocateInode(
		FileSystem,
		BlockGroupHint,
		&InodeNumber,
		FileType == FILE_TYPE_DIRECTORY
	);

	if (FAILED(Status))
	{
		DbgPrint("Ext2: Could not allocate inode: %s", RtlGetStatusString(Status));
		goto ReturnCleanup;
	}

#ifdef DEBUG
	// Ensure it DOESN'T exist within the tree, yet.
	AcquireInodeTreeMutex(FileSystem);

	PRBTREE_ENTRY Entry = LookUpItemRbTree(&FileSystem->InodeTree, InodeNumber);
	ASSERT(!Entry && "This inode should not be cached within the inode tree.");

	ReleaseInodeTreeMutex(FileSystem);
#endif

	// We will have to allocate the inode's FCB, too.
	PFCB Fcb = NULL;
	Status = Ext2pOpenInode(
		FileSystem,
		InodeNumber,
		&Fcb,
		false     // ReadFromDisk
	);

	if (FAILED(Status))
	{
		// TODO: we should probably free it here.

		DbgPrint("Ext2: Could not allocate FCB for inode: %s", RtlGetStatusString(Status));
		goto ReturnCleanup;
	}

	// OK, now actually fill in the details.
	PREP_EXT;

	uint16_t InodeMode;

	InodeMode = Ext2FileTypeToInodeMode(FileType);

	// TODO: A proper permission system.  For now, we'll provide some defaults.
	InodeMode |= EXT2_S_IRUSR | EXT2_S_IWUSR | EXT2_S_IXUSR;
	InodeMode |= EXT2_S_IRGRP | EXT2_S_IROTH;

	if (FileType == FILE_TYPE_DIRECTORY) {
		InodeMode |= EXT2_S_IXGRP | EXT2_S_IXOTH;
	}

	Ext->InodeDataIsDirty = true;
	Ext->Inode.Mode = InodeMode;
	Ext->Inode.Uid = 0; // Corresponds to the root user on Linux systems.
	Ext->Inode.Gid = 0; // Unspecified.

	uint32_t CurrentTime = Ext2GetCurrentTime();
	Ext->Inode.AccessTime = CurrentTime;
	Ext->Inode.CreateTime = CurrentTime;
	Ext->Inode.ModifyTime = CurrentTime;

	// Link count is 0 until they add it to a directory.
	Ext->Inode.LinkCount = 0;

	// Set the initial size.  Note that since our implementation of the ext2 file system
	// depends on sparse block allocation, we only need to specify the size.
	Ext->Inode.Size = (uint32_t) AllocationSize;
	if (FileSystem->SuperBlock.Version != 0) {
		Ext->Inode.SizeUpper = (uint32_t)(AllocationSize >> 32);
	}

	Fcb->FileLength = AllocationSize;
	Fcb->FileType = FileType;

	if (SUCCEEDED(Status) && FileType == FILE_TYPE_DIRECTORY)
	{
		// They asked to create a directory.  We need to fill in this directory with some
		// initial data, and then write it back to the original file.
		PEXT2_DIRENT DirEntry = BlockSizeBuffer;

		DirEntry->InodeNumber = InodeNumber;
		DirEntry->RecordLength = sizeof(EXT2_DIRENT) + 4;
		DirEntry->NameLength = 1;
		DirEntry->TypeIndicator = IsGoodOldRev ? 0 : EXT2_FT_DIR;

		memcpy((char*) DirEntry + sizeof(*DirEntry), ".\0\0\0", 4);

		DirEntry = (PEXT2_DIRENT) ((char*) DirEntry + DirEntry->RecordLength);

		DirEntry->InodeNumber = EXT(ParentIfDirectory)->InodeNumber;
		DirEntry->RecordLength = FileSystem->BlockSize - (sizeof(EXT2_DIRENT) + 4);
		DirEntry->NameLength = 2;
		DirEntry->TypeIndicator = IsGoodOldRev ? 0 : EXT2_FT_DIR;

		memcpy((char*) DirEntry + sizeof(*DirEntry), "..\0\0", 4);

		// Then try writing it to the file.
		IO_STATUS_BLOCK IoStatusBlock;
		Status = CcWriteFileMdlFcb(
			Fcb,
			0,   // FileOffset
			BlockSizeBufferMdl,
			0,   // MdlOffset
			FileSystem->BlockSize,
			&IoStatusBlock
		);

		if (FAILED(Status))
		{
			// TODO: Free the associated inode #.
			Ext2DereferenceInode(Fcb);

			goto ReturnCleanup;
		}

		// Add a reference to this inode as well as to the parent inode.
		Ext2AddLinkToInode(Fcb);
		Ext2AddLinkToInode(ParentIfDirectory);
	}

	*OutFcb = Fcb;
	goto ReturnCleanup;
}
