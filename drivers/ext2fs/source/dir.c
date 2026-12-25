/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	dir.c

Abstract:
	This module manages Ext2 directory parsing and lookup logic.

Author:
	iProgramInCpp - 11 November 2026
***/
#include "ext2.h"
#include "inode.h"

static void Ext2DumpDirEnt(PEXT2_DIRENT DirEnt)
{
	DbgPrint("Dirent: Inode %u, Length %u, NameLength %u, TypeIndicator %u", DirEnt->InodeNumber, DirEnt->RecordLength, DirEnt->NameLength, DirEnt->TypeIndicator);
}

BSTATUS Ext2ReadDir(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, uint64_t Offset, uint64_t Version, PIO_DIRECTORY_ENTRY DirectoryEntry)
{
	BSTATUS Status;
	PFCB Fcb = FileObject->Fcb;
	PREP_EXT;
	PEXT2_FILE_SYSTEM FileSystem = Ext->OwnerFS;

	EXT2_DIRENT Dirent;
	uint64_t NewVersion = Ext->Version;

	if (Offset >= Ext2FileSize(Fcb))
		return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);

Retry:
	uint32_t ReadFlags = IO_RW_BYPASS_TYPE_CHECK;

	// Check if this file was modified by comparing the Version with the FCB's version.  If it was,
	// then we need to re-track the current offset.
	//
	// Linux reads directory entries until the current offset is overtaken, probably
	// to avoid looping situations.  We will do the same.
	if (NewVersion != Version && Offset != 0)
	{
		uint64_t CurrentOffset = 0;
		while (CurrentOffset <= Offset)
		{
			Status = IoReadFile(Iosb, FileObject, &Dirent, sizeof(EXT2_DIRENT), ReadFlags, Offset, true, true);
			if (FAILED(Status))
				return IOSB_STATUS(Iosb, Status);

			if (Iosb->BytesRead < sizeof(EXT2_DIRENT))
				return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);

			if (Dirent.RecordLength < sizeof(EXT2_DIRENT)) {
				DbgPrint("ERROR: Record Length for a directory entry is less than expected! TODO (retracking)");
				return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);
			}

			CurrentOffset += Dirent.RecordLength;
		}

		Offset = CurrentOffset;
		Version = NewVersion;
	}

	// Since we can only do reads at the moment, just read.
	Status = IoReadFile(Iosb, FileObject, &Dirent, sizeof(EXT2_DIRENT), ReadFlags, Offset, true, true);
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	if (Iosb->BytesRead < sizeof(EXT2_DIRENT))
		return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);

	// Read the name, and ensure fits within our IO_NAME_MAX-1 characters.
	size_t NameLength = Dirent.NameLength;
	if (FileSystem->SuperBlock.Version == 0)
		NameLength = Dirent.NameLength16;

	if (NameLength > IO_MAX_NAME - 1)
		NameLength = IO_MAX_NAME - 1;

	if (Dirent.RecordLength < sizeof(Dirent) + NameLength)
	{
		DbgPrint("Ext2ReadDir: ERROR: Record Length for a directory entry is less than expected! TODO (non-retracking)");
		Ext2DumpDirEnt(&Dirent);
		return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);
	}

	if (Dirent.InodeNumber == 0)
	{
		// This is a deleted or a padding entry.  Skip this one.
		Offset += Dirent.RecordLength;
		goto Retry;
	}

	if (NameLength == 0)
	{
		DbgPrint("Ext2ReadDir: ERROR: Name length is zero.");
		Ext2DumpDirEnt(&Dirent);
		return IOSB_STATUS(Iosb, STATUS_HARDWARE_IO_ERROR);
	}

	Status = IoReadFile(Iosb, FileObject, &DirectoryEntry->Name, NameLength, ReadFlags, Offset + sizeof(EXT2_DIRENT), true, true);
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	if (Iosb->BytesRead < NameLength)
		return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);

	DirectoryEntry->Name[NameLength] = 0;

	// Also fill in the inode # and type.
	DirectoryEntry->InodeNumber = Dirent.InodeNumber;

	if (FileSystem->SuperBlock.Version == 0)
		DirectoryEntry->Type = FILE_TYPE_UNKNOWN;
	else
		DirectoryEntry->Type = Ext2TypeIndicatorToFileType(Dirent.TypeIndicator);

	Iosb->ReadDir.NextOffset = Offset + Dirent.RecordLength;
	Iosb->ReadDir.Version = NewVersion;

	return IOSB_STATUS(Iosb, STATUS_SUCCESS);
}

static bool Ext2IsRequestedTypeValid(uint32_t CreateOptions, uint32_t FileType)
{
	uint32_t RequestedType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;

	if (RequestedType == FILE_TYPE_UNKNOWN)
		return true;

	return RequestedType == FileType;
}

static uint32_t Ext2pGetInodesBlockGroup(PEXT2_FILE_SYSTEM FileSystem, uint32_t InodeNumber)
{
	uint32_t InodeNo = InodeNumber - 1;

	uint32_t InodesPerGroup = FileSystem->SuperBlock.InodesPerGroup;
	uint32_t BlockGroup = InodeNo / InodesPerGroup;
	return BlockGroup;
}

//
// Creates a directory entry for an FCB.
//
// NOTE: InOutDestFcb can be NULL initially.  If it is NULL, then an inode and FCB will be allocated
// and returned.
//
// NOTE: The directory object's FCB must be locked **exclusive**.
//
// NOTE: InOutDestFcb will come out with a net reference count increase of 1.
//
BSTATUS Ext2CreateLink(
	PFILE_OBJECT DirectoryObject,
	PFCB* InOutDestFcb,
	const char* ParsePath,
	uint32_t FileType,
	uint64_t AllocationSize
)
{
	BSTATUS Status;
	IO_STATUS_BLOCK IoStatusBlock;
	PFCB InitialFcb = DirectoryObject->Fcb;
	PEXT2_FILE_SYSTEM FileSystem = EXT(InitialFcb)->OwnerFS;

	if (EXT(InitialFcb)->Inode.LinkCount == 0)
	{
		DbgPrint("Ext2CreateLink: Tried to add a dir entry to an unreferenced directory.");
		return STATUS_INSUFFICIENT_SPACE;
	}

	uint64_t Offset = 0;
	bool AlreadyResizedTheFile = false;
	EXT2_DIRENT DirEnt, NewDirEnt;
	uint64_t NewEntryOffset;

	size_t ParsePathLengthMax = (FileSystem->SuperBlock.Version == 0) ? 0xFFFF : 0xFF;
	size_t ParsePathLength = strlen(ParsePath);
	if (ParsePathLength >= ParsePathLengthMax)
	{
		// I'm sorry, but this is not allowed.
		return STATUS_NAME_TOO_LONG;
	}

	// Calculate the required space for this directory entry.  Make sure it's aligned to 4 bytes.
	int RequiredSpace = strlen(ParsePath) + sizeof(EXT2_DIRENT);
	RequiredSpace = (RequiredSpace + 3) & ~3;

	while (true)
	{
		bool NeedToReadDirEnt = true;

		// First, if we've reached the end of the directory, allocate a new block.
		if (Offset + sizeof(EXT2_DIRENT) >= InitialFcb->FileLength)
		{
			ASSERT(!AlreadyResizedTheFile);
			AlreadyResizedTheFile = true;

			// The new entry will be located at the file's length.
			NewEntryOffset = InitialFcb->FileLength;

			// We will allocate at least one extra block.  If the file system is non-standard,
			// by this directory having a non-block-aligned size, this will fix it.
			uint64_t NewBlockOffset = (NewEntryOffset + FileSystem->BlockSize - 1)
				& ~(FileSystem->BlockSize - 1);

			uint64_t NewSize = NewBlockOffset + FileSystem->BlockSize;

			// The total amount of bytes allocated for our empty entry.
			uint16_t RecordSize = (uint16_t)(NewSize - NewEntryOffset);

			// First, reserve the space.
			Status = Ext2ResizeFile(InitialFcb, NewSize);

			if (FAILED(Status)) {
				DbgPrint("Ext2: Could not resize directory to %llu bytes. %s", NewSize, RtlGetStatusString(Status));
				return Status;
			}

			// Then add the empty entry.
			memset(&DirEnt, 0, sizeof DirEnt);

			DirEnt.InodeNumber = 0;
			DirEnt.NameLength = 0;
			DirEnt.TypeIndicator = 0;
			DirEnt.RecordLength = RecordSize;
			NeedToReadDirEnt = false;

			Status = CcWriteFileCopy(
				DirectoryObject,
				NewEntryOffset,
				&DirEnt,
				sizeof DirEnt,
				&IoStatusBlock
			);

			if (FAILED(Status))
			{
				DbgPrint(
					"Ext2: Could not write new dir entry: %s. "
					"Trying to revert directory size modification.",
					RtlGetStatusString(Status)
				);

				UNUSED BSTATUS Status2;
				Status2 = Ext2ResizeFile(InitialFcb, NewEntryOffset);

				if (FAILED(Status2))
				{
					DbgPrint(
						"Ext2: Well, uhh, that failed too.  Bummer.  %s",
						RtlGetStatusString(Status2)
					);
				}

				return Status;
			}

			// After this, we'll have a new entry to read.
			Offset = NewEntryOffset;
		}

		if (NeedToReadDirEnt)
		{
			Status = CcReadFileCopy(
				DirectoryObject,
				Offset,
				&DirEnt,
				sizeof(EXT2_DIRENT),
				&IoStatusBlock
			);

			if (FAILED(Status))
			{
				DbgPrint(
					"Ext2: Could not read a directory entry: %s. ",
					RtlGetStatusString(Status)
				);
				return Status;
			}
		}

		size_t NameLength = DirEnt.NameLength;
		if (FileSystem->SuperBlock.Version == 0)
			NameLength = DirEnt.NameLength16;

		if (DirEnt.RecordLength < sizeof(EXT2_DIRENT) + NameLength)
		{
			DbgPrint("Ext2: Corrupt record length in directory entry.  Aborting.");
			return STATUS_INSUFFICIENT_SPACE;
		}

		if (DirEnt.InodeNumber == 0) {
			// For placeholder directory entries, force their name length to 0 to
			// make the calculations behave as if we're directly overwriting
			NameLength = 0;
		}
		else if (NameLength == 0) {
			DbgPrint("Ext2: Bad name length in directory entry.  Aborting.");
			return STATUS_INSUFFICIENT_SPACE;
		}

		// Check if there is space inside of this directory entry.
		int FreeSpace = (int)DirEnt.RecordLength - NameLength;

		if (NameLength != 0) {
			FreeSpace -= sizeof(EXT2_DIRENT);
		}

		if (FreeSpace < RequiredSpace)
		{
			// Not enough space here, skip this entry and try again.
			Offset += DirEnt.RecordLength;
			continue;
		}

		// There is enough space here!
		break;
	}

	// We have enough space.  Calculate the details we need to insert the next entry.
	size_t NameLength = DirEnt.NameLength;
	if (FileSystem->SuperBlock.Version == 0)
		NameLength = DirEnt.NameLength16;

	size_t NewRecordLengthForThisDirEnt;

	if (DirEnt.InodeNumber != 0)
	{
		NewRecordLengthForThisDirEnt = sizeof(EXT2_DIRENT) + NameLength;
		NewRecordLengthForThisDirEnt = (NewRecordLengthForThisDirEnt + 3) & ~3;

		// Make sure the offset is aligned to 4 and can fit the entry we're looking to modify.
		NewEntryOffset = Offset + NewRecordLengthForThisDirEnt;
		NewEntryOffset = (NewEntryOffset + 3) & ~3;
	}
	else
	{
		// Directly overwrite this entry.
		NewRecordLengthForThisDirEnt = 0;
		NewEntryOffset = Offset;
	}

	PFCB NewFcb = *InOutDestFcb;
	if (!NewFcb)
	{
		Status = Ext2CreateInode(
			FileSystem,
			&NewFcb,
			AllocationSize,
			FileType,
			Ext2pGetInodesBlockGroup(FileSystem, EXT(InitialFcb)->InodeNumber),
			DirectoryObject->Fcb
		);

		if (FAILED(Status))
		{
			DbgPrint("Ext2: Failed to allocate inode: %s", RtlGetStatusString(Status));
			return Status;
		}
	}
	else
	{
		Ext2ReferenceInode(NewFcb);
		FileType = NewFcb->FileType;
	}

	memset(&NewDirEnt, 0, sizeof NewDirEnt);

	NewDirEnt.InodeNumber = EXT(NewFcb)->InodeNumber;
	NewDirEnt.RecordLength = DirEnt.RecordLength - NewRecordLengthForThisDirEnt;
	NewDirEnt.NameLength16 = ParsePathLength;

	if (FileSystem->SuperBlock.Version != 0) {
		NewDirEnt.TypeIndicator = Ext2FileTypeToTypeIndicator(FileType);
	}

	// Try and write the file's name.  Note that this write always happens inside free space,
	// so if subsequent writes fail, this should be fine.
	Status = CcWriteFileCopy(
		DirectoryObject,
		NewEntryOffset + sizeof(EXT2_DIRENT),
		ParsePath,
		ParsePathLength,
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
	FailureCase:
		Ext2DereferenceInode(NewFcb);
		return Status;
	}

	// Try and write the new directory entry's header.
	Status = CcWriteFileCopy(
		DirectoryObject,
		NewEntryOffset,
		&NewDirEnt,
		sizeof(NewDirEnt),
		&IoStatusBlock
	);

	if (FAILED(Status))
	{
		goto FailureCase;
	}

	// OK, here comes the moment of truth.  We may need to modify the previous entry to point
	// to our current one.
	if (NewRecordLengthForThisDirEnt != 0)
	{
		uint16_t OldRecordLength = DirEnt.RecordLength;
		DirEnt.RecordLength = (uint16_t)(NewEntryOffset - Offset);
		Status = CcWriteFileCopy(
			DirectoryObject,
			Offset,
			&DirEnt,
			sizeof(DirEnt),
			&IoStatusBlock
		);

		if (FAILED(Status))
		{
			// Well, we couldn't write it.  Hopefully CcWriteFileCopy didn't do a PARTIAL write...
			// that would be REALLY bad.
			DirEnt.RecordLength = OldRecordLength;

			// Try writing the old one over.  We don't care if this fails.
			(void) CcWriteFileCopy(
				DirectoryObject,
				Offset,
				&DirEnt,
				sizeof(DirEnt),
				&IoStatusBlock
			);

			goto FailureCase;
		}
	}

	// OK, the write has succeeded.  Let's reference the inode, and return it.
	Ext2AddLinkToInode(NewFcb);

	*InOutDestFcb = NewFcb;
	return STATUS_SUCCESS;
}

BSTATUS Ext2ParseDir(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	const char* ParsePath,
	UNUSED int ParseLoopCount,
	PIO_PARSE_CONTEXT ParseContext
)
{
	BSTATUS Status;
	PFCB InitialFcb = FileObject->Fcb;
	bool IsLockedShared = true;

	uint32_t CreateOptions = ParseContext->CreateOptions;
	uint32_t CreateDisposition = ParseContext->CreateDisposition;

	if (InitialFcb->FileType == FILE_TYPE_SYMBOLIC_LINK)
	{
		// TODO
		ASSERT(!"Symlink Parse Not Implemented");
		return IOSB_STATUS(Iosb, STATUS_UNIMPLEMENTED);
	}

	if (InitialFcb->FileType != FILE_TYPE_DIRECTORY)
	{
		// This is a file or something else, so only return success
		// if there are no remaining path components remaining.
		if (ParsePath && *ParsePath != '\0')
		{
			return IOSB_STATUS(Iosb, STATUS_NOT_A_DIRECTORY);
		}

		if (!Ext2IsRequestedTypeValid(CreateOptions, InitialFcb->FileType))
		{
			// TODO: a status for every other type mismatch, or is this enough?
			if ((CreateOptions & IO_FILE_TYPE_CREATE_MASK) == FILE_TYPE_DIRECTORY)
				return IOSB_STATUS(Iosb, STATUS_NOT_A_DIRECTORY);
			else
				return IOSB_STATUS(Iosb, STATUS_TYPE_MISMATCH);
		}

		if (CreateDisposition == IO_CREATE)
		{
			return IOSB_STATUS(Iosb, STATUS_NAME_COLLISION);
		}

		if (CreateDisposition == IO_TRUNCATE || CreateDisposition == IO_TRUNCATE_OR_CREATE)
		{
			Status = Ext2ResizeFile(InitialFcb, ParseContext->AllocationSize);
			if (FAILED(Status))
			{
				DbgPrint("Ext2ParseDir: Failed to truncate file: %s", RtlGetStatusString(Status));
				return IOSB_STATUS(Iosb, Status);
			}

			Iosb->ParseDir.ResultCode = IO_FILE_OVERWRITTEN;
		}
		else
		{
			Iosb->ParseDir.ResultCode = IO_FILE_OPENED;
		}

		Iosb->ParseDir.FoundFcb = InitialFcb;
		Iosb->ParseDir.ReparsePath = NULL;

		if (CreateDisposition == IO_SUPERSEDE)
		{
			// The caller will have done the superseding, not us.
			Iosb->ParseDir.ResultCode = IO_FILE_SUPERSEDED;
		}

		Ext2ReferenceInode(InitialFcb);
		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

	if (*ParsePath == '\0' || *ParsePath == OB_PATH_SEPARATOR)
	{
		if (!Ext2IsRequestedTypeValid(CreateOptions, FILE_TYPE_DIRECTORY))
		{
			return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
		}

		if (CreateDisposition == IO_TRUNCATE ||
			CreateDisposition == IO_TRUNCATE_OR_CREATE ||
			CreateDisposition == IO_SUPERSEDE)
		{
			return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
		}

		if (CreateDisposition == IO_CREATE)
		{
			return IOSB_STATUS(Iosb, STATUS_NAME_COLLISION);
		}

		Iosb->ParseDir.FoundFcb = InitialFcb;
		Iosb->ParseDir.ReparsePath = NULL;
		Iosb->ParseDir.ResultCode = IO_FILE_OPENED;
		Ext2ReferenceInode(InitialFcb);
		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

TryAgain:
	// This is a directory, so let's read it until we find something.
	// Note: The FCB is locked shared now.
	IO_STATUS_BLOCK Iosb2;
	IO_DIRECTORY_ENTRY DirEnt;
	uint64_t Offset = 0, Version = 0;

	bool IsLastPathComponent = true;

	uint32_t FileType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;
	if (FileType == FILE_TYPE_UNKNOWN)
		FileType = FILE_TYPE_FILE;

	for (const char* Ptr = ParsePath; *Ptr != 0; Ptr++)
	{
		if (*Ptr == OB_PATH_SEPARATOR) {
			IsLastPathComponent = false;
			break;
		}
	}

	while (true)
	{
		uint64_t OldOffset = Offset;
		uint64_t OldVersion = Version;

		Status = Ext2ReadDir(&Iosb2, FileObject, Offset, Version, &DirEnt);
		if (Status == STATUS_END_OF_FILE)
			break;

		if (FAILED(Status))
			return IOSB_STATUS(Iosb, Status);

		Offset  = Iosb2.ReadDir.NextOffset;
		Version = Iosb2.ReadDir.Version;

		size_t Match = ObMatchPathName(DirEnt.Name, ParsePath);
		if (!Match)
			continue;

		PFCB FoundFcb = NULL;
		PFCB FcbToRemove = NULL;
		PEXT2_FILE_SYSTEM FileSystem = EXT(InitialFcb)->OwnerFS;
		Status = Ext2OpenInode(FileSystem, DirEnt.InodeNumber, &FoundFcb);
		if (FAILED(Status))
			return IOSB_STATUS(Iosb, Status);

		// If we're trying to supersede, check what exactly we're trying to supersede, and whether
		// this is the last path component.
		if (CreateDisposition == IO_SUPERSEDE && IsLastPathComponent)
		{
			if (FoundFcb->FileType == FILE_TYPE_DIRECTORY)
			{
				// Supersedure cannot happen.
				return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
			}

			if (IsLockedShared)
			{
				IoUnlockFcb(InitialFcb);
				IoLockFcbExclusive(InitialFcb);
				IsLockedShared = false;
				goto TryAgain;
			}

			// Swap the FCB in place, the old FCB will be dereferenced and deleted on close.
			PFCB NewFcb = NULL;
			Status = Ext2CreateInode(
				FileSystem,
				&NewFcb,
				ParseContext->AllocationSize,
				FileType,
				Ext2pGetInodesBlockGroup(FileSystem, EXT(InitialFcb)->InodeNumber),
				InitialFcb
			);

			if (FAILED(Status))
			{
				DbgPrint(
					"Ext2ParseDir: Supersedure of path '%s' failed: %s",
					ParsePath,
					RtlGetStatusString(Status)
				);
				return IOSB_STATUS(Iosb, Status);
			}

			// The version number shouldn't have changed, since we re-locked the directory
			// as exclusive.
			ASSERT(OldVersion == Version);

			// All we need to do is patch the inode number in-place, so this is easy.
			// The InodeNumber is the first field inside an ext2 dirent.
			//
			// TODO: Byte-swap for big-endian platforms.
			uint32_t NewInodeNumber = EXT(NewFcb)->InodeNumber;

			static_assert(offsetof(EXT2_DIRENT, InodeNumber) == 0, "InodeNumber should be the first field.");
			static_assert(sizeof(NewInodeNumber) == 4, "An inode number is 4 bytes on ext2.");

			Status = CcWriteFileCopy(
				FileObject,
				OldOffset,
				&NewInodeNumber,
				sizeof(NewInodeNumber),
				&Iosb2
			);

			if (FAILED(Status))
			{
				Ext2DereferenceInode(NewFcb);
				DbgPrint(
					"Ext2ParseDir: Supersedure of path '%s' failed, because Inode Number couldn't be patched: %s",
					ParsePath,
					RtlGetStatusString(Status)
				);
				return IOSB_STATUS(Iosb, Status);
			}

			// Dereference the old FCB and put the new FCB in its place.
			Ext2AddLinkToInode(NewFcb);
			Ext2RemoveLinkForInode(FcbToRemove);
			Ext2DereferenceInode(FoundFcb);

			FoundFcb = NewFcb;
			Iosb->ParseDir.ResultCode = IO_FILE_SUPERSEDED;
		}

		// Path name matched, so return the new FCB.
		Iosb->ParseDir.FoundFcb = FoundFcb;
		Iosb->ParseDir.ReparsePath = ParsePath + Match;
		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

	// Not Found
	if (CreateDisposition != IO_CREATE &&
		CreateDisposition != IO_CREATE_OR_OPEN &&
		CreateDisposition != IO_TRUNCATE_OR_CREATE &&
		CreateDisposition != IO_SUPERSEDE)
	{
		return IOSB_STATUS(Iosb, STATUS_NAME_NOT_FOUND);
	}

	// If this is not the last path component, DON'T create it.
	if (!IsLastPathComponent)
	{
		return IOSB_STATUS(Iosb, STATUS_NAME_NOT_FOUND);
	}

	PEXT2_FILE_SYSTEM FileSystem = EXT(InitialFcb)->OwnerFS;
	size_t ParsePathLengthMax = (FileSystem->SuperBlock.Version == 0) ? 0xFFFF : 0xFF;

	size_t ParsePathLength = strlen(ParsePath);
	if (ParsePathLength >= ParsePathLengthMax)
	{
		// I'm sorry, but this is not allowed.
		return IOSB_STATUS(Iosb, STATUS_NAME_TOO_LONG);
	}

	// We need exclusive access to this directory for that.
	if (IsLockedShared)
	{
		IoUnlockFcb(InitialFcb);
		IoLockFcbExclusive(InitialFcb);
		IsLockedShared = false;

		// NOTE: We retry the ENTIRE lookup, because the directory's contents may have changed.
		goto TryAgain;
	}

	PFCB NewFcb = NULL;
	Status = Ext2CreateLink(
		FileObject,
		&NewFcb,
		ParsePath,
		FileType,
		ParseContext->AllocationSize
	);

	if (FAILED(Status))
	{
		return IOSB_STATUS(Iosb, Status);
	}

	Iosb->ParseDir.FoundFcb = NewFcb;
	Iosb->ParseDir.ReparsePath = NULL;
	Iosb->ParseDir.ResultCode = IO_FILE_CREATED;

	return IOSB_STATUS(Iosb, STATUS_SUCCESS);
}

BSTATUS Ext2Unlink(
	PFILE_OBJECT DirectoryObject,
	const char* SearchName,
	PFCB SearchFcbForFileId,
	bool AllowRemoveDirectory
)
{
	BSTATUS Status = STATUS_NAME_NOT_FOUND;
	IO_DIRECTORY_ENTRY DirectoryEntry, PreviousDirectoryEntry;
	IO_STATUS_BLOCK IoStatusBlock;
	PEXT2_FILE_SYSTEM FileSystem = EXT(DirectoryObject->Fcb)->OwnerFS;
	bool HavePreviousDirectoryEntry = false;
	bool IsGoodOldRev = FileSystem->SuperBlock.Version == 0;

	if (!SearchName && !SearchFcbForFileId) {
		ASSERT(!"Invalid arguments for Ext2Unlink");
		return STATUS_INVALID_PARAMETER;
	}

	uint32_t SearchInodeNumber = 0;
	if (SearchFcbForFileId) {
		SearchInodeNumber = EXT(SearchFcbForFileId)->InodeNumber;
	}

	// We have to read the directory to scan it first.
	//
	// Note: The generation shouldn't change, because we have the dir's lock in exclusive mode.
	uint64_t Generation = 0;
	uint64_t Offset = 0;
	uint64_t LastOffset = 0;

	while (true)
	{
		IO_STATUS_BLOCK IoStatusBlock;
		Status = Ext2ReadDir(
			&IoStatusBlock,
			DirectoryObject,
			Offset,
			Generation,
			&DirectoryEntry
		);

		if (Status == STATUS_END_OF_FILE)
		{
			// End of file, yet we didn't find the name we're looking to remove. Sorry.
			Status = STATUS_NAME_NOT_FOUND;
			break;
		}

		if (FAILED(Status)) {
			break;
		}

		// Note: SearchInodeNumber == 0 && SearchName == NULL is an invalid combination
		// and filtered out earlier.
		if ((SearchInodeNumber == 0 || DirectoryEntry.InodeNumber == SearchInodeNumber) &&
			(SearchName == NULL || strcmp(DirectoryEntry.Name, SearchName) == 0))
		{
			// Found the entry.
			//
			// NOTE: Find by inode # is only used with directories, so grabbing the entry is
			// sufficient.  I don't think there is a way to make hard links to directories
			// on any file system I plan to support.
			Status = STATUS_SUCCESS;
			break;
		}

		ASSERT(
			(Generation == 0 || Generation == IoStatusBlock.ReadDir.Version) &&
			"The directory changed under our nose.  Do you have the containing FCB's lock acquired "
			"exclusively?"
		);

		if (Generation != 0 && Generation != IoStatusBlock.ReadDir.Version)
		{
			// Re-start the lookup.  Note that we should NEVER reach this point, but we should at
			// least give the code a "safe hatch" to come out of.
			Generation = 0;
			Offset = 0;
			continue;
		}

		LastOffset = Offset;
		Generation = IoStatusBlock.ReadDir.Version;
		Offset = IoStatusBlock.ReadDir.NextOffset;

		memcpy(&PreviousDirectoryEntry, &DirectoryEntry, sizeof(DirectoryEntry));
		HavePreviousDirectoryEntry = true;
	}

	if (FAILED(Status))
	{
		DbgPrint(
			"Ext2Unlink: Name '%s'/inode %llu FAILED: %s",
			SearchName,
			SearchInodeNumber,
			RtlGetStatusString(Status)
		);
		return Status;
	}

	// Found the entry.
	//
	// However, we can't delete it if it's the first entry.  We DON'T need to do that anyway
	// since the first entry is most likely ".", a self-reference.
	if (!HavePreviousDirectoryEntry)
	{
		return STATUS_UNIMPLEMENTED;
	}

	EXT2_DIRENT Ext2DirEnt, PrevExt2DirEnt;
	// Read the two directory entries.  Ext2DirEnt corresponds to the DirectoryEntry, and
	// PrevExt2DirEnt corresponds to the PreviousDirectoryEntry.

	Status = CcReadFileCopy(
		DirectoryObject,
		Offset,
		&Ext2DirEnt,
		sizeof(Ext2DirEnt),
		&IoStatusBlock
	);

	if (FAILED(Status)) {
		DbgPrint("Ext2Unlink: Failed to read directory entry to remove: %s", RtlGetStatusString(Status));
		return Status;
	}

	Status = CcReadFileCopy(
		DirectoryObject,
		LastOffset,
		&PrevExt2DirEnt,
		sizeof(PrevExt2DirEnt),
		&IoStatusBlock
	);

	if (FAILED(Status)) {
		DbgPrint("Ext2Unlink: Failed to read directory entry to modify: %s", RtlGetStatusString(Status));
		return Status;
	}

	// The directory entries have been read.  Now, we need to fetch the inode to remove.
	ASSERT(
		DirectoryEntry.InodeNumber < 0x100000000ULL
		&& (uint32_t) DirectoryEntry.InodeNumber == Ext2DirEnt.InodeNumber
		&& "The requested inode number is different from that of the directory entry... somehow."
	);

	PFCB InodeToRemove;
	Status = Ext2OpenInode(EXT(DirectoryObject->Fcb)->OwnerFS, Ext2DirEnt.InodeNumber, &InodeToRemove);
	if (FAILED(Status)) {
		DbgPrint("Ext2Unlink: Could not load inode %u to remove.", Ext2DirEnt.InodeNumber);
		return Status;
	}

	// Check if we can remove this.
	bool NeedUnlockFcb = false;
	bool NeedRemoveExtraReferences = false;
	if (InodeToRemove->FileType == FILE_TYPE_DIRECTORY)
	{
		if (!AllowRemoveDirectory)
		{
			Ext2DereferenceInode(InodeToRemove);
			return STATUS_IS_A_DIRECTORY;
		}

		EXT2_DIRENT Ext2DirEntSub;
		NeedRemoveExtraReferences = true;
		NeedUnlockFcb = true;
		IoLockFcbExclusive(InodeToRemove);

		// We still need to ensure that that directory isn't empty.
		bool IsDirectoryEmpty = true;
		uint64_t Offset = 0;
		while (true)
		{
			char Buffer[4];

			Status = CcReadFileCopyFcb(
				InodeToRemove,
				Offset,
				&Ext2DirEntSub,
				sizeof (Ext2DirEntSub),
				&IoStatusBlock
			);

			if (Status == STATUS_END_OF_FILE) {
				break;
			}

			if (FAILED(Status))
			{
			FailedToReadDirectoryContents:
				DbgPrint(
					"Ext2Unlink: Could not read from directory we're trying to remove: %s",
					RtlGetStatusString(Status)
				);
				IoUnlockFcb(InodeToRemove);
				Ext2DereferenceInode(InodeToRemove);
				return Status;
			}

			if (Ext2DirEntSub.RecordLength < sizeof(EXT2_DIRENT)) {
				DbgPrint("Ext2Unlink: Corrupted directory.  RecordLength: %u", Ext2DirEntSub.RecordLength);
				Status = STATUS_HARDWARE_IO_ERROR; // TODO: STATUS_SOFTWARE_IO_ERROR.
				break;
			}

			if (Ext2DirEntSub.InodeNumber == 0) {
				// This is a padding entry.
				Offset += Ext2DirEntSub.RecordLength;
				continue;
			}

			if (Ext2DirEntSub.NameLength == 0 || Ext2DirEntSub.NameLength > 2 ||
				(IsGoodOldRev && Ext2DirEntSub.NameLength16 > 2))
			{
				// The name is already too long, so we don't need to read it.
				IsDirectoryEmpty = false;
				break;
			}

			Status = CcReadFileCopyFcb(
				InodeToRemove,
				Offset + sizeof(Ext2DirEntSub),
				Buffer,
				Ext2DirEntSub.NameLength,
				&IoStatusBlock
			);

			if (FAILED(Status)) {
				goto FailedToReadDirectoryContents;
			}

			Buffer[Ext2DirEntSub.NameLength] = 0;

			if (strcmp(Buffer, ".") == 0 || strcmp(Buffer, "..") == 0) {
				// We expect this entry to be there.
				Offset += Ext2DirEntSub.RecordLength;
				continue;
			}

			DbgPrint("Found entry %s", Buffer);
			IsDirectoryEmpty = false;
			break;
		}

		// After all that, we can determine if the directory is empty or not.
		//
		// If the directory is empty, we can proceed to removal.
		if (!IsDirectoryEmpty)
		{
			// The directory is not empty, so we can't remove it.
			IoUnlockFcb(InodeToRemove);
			Ext2DereferenceInode(InodeToRemove);
			return STATUS_DIRECTORY_NOT_EMPTY;
		}
	}

	uint32_t PrevDirEntBlock = LastOffset >> FileSystem->SuperBlock.BlockSizeLog2;
	uint32_t CurrentDirEntBlock = Offset >> FileSystem->SuperBlock.BlockSizeLog2;

	if (PrevDirEntBlock == CurrentDirEntBlock)
	{
		// Expand the previous directory entry to cover this one's space, too.
		PrevExt2DirEnt.RecordLength += Ext2DirEnt.RecordLength;

		Status = CcWriteFileCopy(
			DirectoryObject,
			LastOffset,
			&PrevExt2DirEnt,
			sizeof(PrevExt2DirEnt),
			&IoStatusBlock
		);
	}
	else
	{
		Ext2DirEnt.NameLength = 0;
		Ext2DirEnt.TypeIndicator = 0;
		Ext2DirEnt.InodeNumber = 0;

		Status = CcWriteFileCopy(
			DirectoryObject,
			Offset,
			&Ext2DirEnt,
			sizeof(Ext2DirEnt),
			&IoStatusBlock
		);
	}

	if (FAILED(Status)) {
		DbgPrint("Ext2Unlink: Failed to write the modified directory entry.");
		Ext2DereferenceInode(InodeToRemove);
		return Status;
	}

	// The directory has been mutated.  Now, remove a link from the inode, and return.
	Ext2RemoveLinkForInode(InodeToRemove);

	// If this is a directory, we need to remove two more references: one to the parent directory,
	// and one to the removed inode itself.
	if (NeedRemoveExtraReferences)
	{
		Ext2RemoveLinkForInode(DirectoryObject->Fcb);
		Ext2RemoveLinkForInode(InodeToRemove);
	}

	if (NeedUnlockFcb) {
		IoUnlockFcb(InodeToRemove);
	}

	Ext2DereferenceInode(InodeToRemove);
	return STATUS_SUCCESS;
}

// Like Ext2CreateLink, but just the part that gets exposed as a dispatch routine.
BSTATUS Ext2MakeHardLink(PFILE_OBJECT DirectoryObject, const char* NewName, PFCB DestinationFile)
{
	if (!DestinationFile)
	{
		// Use ParseDir with IO_CREATE in its parse context!
		DbgPrint("Ext2MakeHardLink: DestinationFile is NULL");
		return STATUS_INVALID_PARAMETER;
	}

	// Note: FileType and AllocationSize are ignored.  They're only relevant when the inode
	// wasn't already provided (DestinationFile == NULL)
	return Ext2CreateLink(
		DirectoryObject,
		&DestinationFile,
		NewName,
		0,   // FileType
		0    // AllocationSize
	);
}
