/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	file.c

Abstract:
	This module implements the file object and FCB dispatcher
	for the temporary file system.

Author:
	iProgramInCpp - 3 November 2025
***/
#include "tmpfs.h"
#include <cc.h>

static_assert(PFN_INVALID == 0xFFFFFFFF || (uint64_t) PFN_INVALID == 0xFFFFFFFFFFFFFFFF, "PFN must be filled with 1s");

#define TMPFS_TIMEOUT 2000
#define TMPFS_MUTEX_LEVEL 3 // TODO: We may want to outright remove mutex levels.

#define EXT(Fcb) ((PTMPFS_EXT) (Fcb)->Extension)

#define PREP_EXT PTMPFS_EXT Ext = EXT(Fcb)
#define PREP_EXT_PARENT PTMPFS_EXT ParentExt = EXT(ParentFcb)

// LOCK ORDER: Do *NOT* enter the parent mutex, and THEN a child's mutex.
// The lock ordering has been established to be backwards because of TmpRemoveDir.

static uint64_t NextTmpfsInodeNumber = 1;

static uint32_t TmpfsMarker = 0x46504D54;

void TmpPurgeViewsForDeletedFileIfNeeded(PFCB Fcb);

void TmpAddLink(PFCB Fcb)
{
	EXT(Fcb)->LinkCount++;
}

void TmpRemoveLink(PFCB Fcb)
{
	UNUSED size_t OldRefCount;

	OldRefCount = EXT(Fcb)->LinkCount--;
	ASSERT(EXT(Fcb)->LinkCount < OldRefCount);

	TmpPurgeViewsForDeletedFileIfNeeded(Fcb);
}

void TmpReferenceFcb(PFCB Fcb)
{
	PREP_EXT;
	AtAddFetch(Ext->ReferenceCount, 1);
}

void TmpDereferenceFcb(PFCB Fcb)
{
	PREP_EXT;
	if (AtAddFetch(Ext->ReferenceCount, -1) == 0)
	{
		DbgPrint("TmpDereferenceFcb(%p) DELETING!", Fcb);

		for (size_t i = 0; i < Ext->PageListCount; i++)
		{
			if (Ext->PageList[i] != PFN_INVALID) {
				MmFreePhysicalPage(Ext->PageList[i]);
			}
		}

		if (Ext->PageList) {
			MmFreePool(Ext->PageList);
		}

		IoFreeFcb(Fcb);
	}
}

void TmpPurgeViewsForDeletedFileIfNeeded(PFCB Fcb)
{
	if (EXT(Fcb)->LinkCount != 0)
		return;

	//DbgPrint("Fcb %p has link count of 0, so purging all views!", Fcb);
	CcPurgeViewsForFile(Fcb);
}

bool TmpFileSeekable(UNUSED PFCB Fcb)
{
	return true;
}

BSTATUS TmpResize(PFCB Fcb, uint64_t NewLength);

BSTATUS TmpBackingMemory(PIO_STATUS_BLOCK Iosb, PFCB Fcb, uint64_t Offset)
{
	PREP_EXT;
	if (Fcb->FileType == FILE_TYPE_DIRECTORY)
		return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);

	if (Offset >= Fcb->FileLength)
		return IOSB_STATUS(Iosb, STATUS_OUT_OF_FILE_BOUNDS);

	BSTATUS Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	if (Ext->PageListCount == 0 && Fcb->FileLength != 0)
	{
		BSTATUS Status = TmpResize(Fcb, Fcb->FileLength);
		if (FAILED(Status))
		{
			KeReleaseMutex(&Ext->Lock);
			return IOSB_STATUS(Iosb, Status);
		}
	}

	Offset /= PAGE_SIZE;
	ASSERT(Offset < Ext->PageListCount);

	if (Ext->PageList[Offset] == PFN_INVALID)
	{
		// Allocate a new page, fill it in with the initial memory if needed,
		// and assign it to the page list.
		MMPFN Pfn = MmAllocatePhysicalPage();
		if (Pfn == PFN_INVALID)
		{
			// uh oh.
			DbgPrint("TmpBackingMemory not enough memory!");
			KeReleaseMutex(&Ext->Lock);
			return IOSB_STATUS(Iosb, STATUS_INSUFFICIENT_MEMORY);
		}

		Ext->PageList[Offset] = Pfn;

		// Physical pages are initialized to zero automatically.
		if (Ext->InitialAddress && Offset * PAGE_SIZE < Ext->InitialLength)
		{
			MmBeginUsingHHDM();
			void* AddressDest = MmGetHHDMOffsetAddrPfn(Pfn);

			size_t Size = PAGE_SIZE;
			if (Size > Ext->InitialLength - Offset * PAGE_SIZE)
				Size = Ext->InitialLength - Offset * PAGE_SIZE;

			memcpy(AddressDest, (uint8_t*) Ext->InitialAddress + Offset * PAGE_SIZE, Size);
			MmEndUsingHHDM();
		}
	}

	Iosb->BackingMemory.PhysicalAddress = Ext->PageList[Offset] * PAGE_SIZE;
	MmPageAddReference(Ext->PageList[Offset]);

	KeReleaseMutex(&Ext->Lock);
	return IOSB_STATUS(Iosb, STATUS_SUCCESS);
}

BSTATUS TmpRead(PIO_STATUS_BLOCK Iosb, PFCB Fcb, uint64_t Offset, PMDL MdlBuffer, uint32_t Flags)
{
	// TODO
	(void) Fcb;
	(void) Offset;
	(void) MdlBuffer;
	(void) Flags;
	DbgPrint("NYI TmpRead.  Use the cache instead!");
	return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);
}

BSTATUS TmpWrite(PIO_STATUS_BLOCK Iosb, PFCB Fcb, uint64_t Offset, PMDL MdlBuffer, uint32_t Flags)
{
	// TODO
	(void) Fcb;
	(void) Offset;
	(void) MdlBuffer;
	(void) Flags;
	DbgPrint("NYI TmpWrite.  Use the cache instead!");
	return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);
}

BSTATUS TmpResize(PFCB Fcb, uint64_t NewLength)
{
	PREP_EXT;
	uint64_t LengthPages = ((NewLength + PAGE_SIZE - 1) / PAGE_SIZE);
#ifdef IS_32_BIT
	if (LengthPages >= 524288)
		return STATUS_INSUFFICIENT_MEMORY;
#endif

	BSTATUS Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	uint64_t OldLength = Fcb->FileLength;
	Fcb->FileLength = NewLength;

	if (Ext->PageListCount < LengthPages)
	{
		size_t NewPageListCount = Ext->PageListCount;
		while (NewPageListCount < (size_t) LengthPages)
		{
			if (NewPageListCount < 2)
				NewPageListCount = 2;

			size_t NewNewPLC = NewPageListCount * 3 / 2;
			if (NewNewPLC < NewPageListCount)
			{
				// overflow
				NewPageListCount = (size_t) LengthPages;
				break;
			}

			NewPageListCount = NewNewPLC;
		}

		PMMPFN NewPageList = MmAllocatePool(POOL_NONPAGED, sizeof(MMPFN) * NewPageListCount);
		if (!NewPageList)
		{
			Fcb->FileLength = OldLength;
			KeReleaseMutex(&Ext->Lock);
			return STATUS_INSUFFICIENT_MEMORY;
		}

		if (Ext->PageList)
		{
			memcpy(NewPageList, Ext->PageList, sizeof(MMPFN) * Ext->PageListCount);
			memset(NewPageList + Ext->PageListCount, 0xFF, sizeof(MMPFN) * (NewPageListCount - Ext->PageListCount));
			MmFreePool(Ext->PageList);
		}
		else
		{
			memset(NewPageList, 0xFF, sizeof(MMPFN) * NewPageListCount);
		}

		Ext->PageList = NewPageList;
		Ext->PageListCount = NewPageListCount;
	}
	else if (LengthPages == 0)
	{
		// Free everything.
		for (size_t i = 0; i < Ext->PageListCount; i++)
		{
			if (Ext->PageList[i] != PFN_INVALID) {
				MmFreePhysicalPage(Ext->PageList[i]);
			}
		}

		MmFreePool(Ext->PageList);
		Ext->PageList = NULL;
		Ext->PageListCount = 0;
	}
	else if (Ext->PageListCount > LengthPages * 3)
	{
		// Try and shrink it.
		size_t NewPageListCount = (size_t) LengthPages;
		PMMPFN NewPageList = MmAllocatePool(POOL_NONPAGED, sizeof(MMPFN) * NewPageListCount);
		if (!NewPageList)
		{
			// Can't reduce the size of the page list, but this is a non-fatal error.
			// It'll just be bigger than necessary for a bit.
			KeReleaseMutex(&Ext->Lock);
			return STATUS_SUCCESS;
		}

		if (Ext->PageList)
		{
			memcpy(NewPageList, Ext->PageList, sizeof(MMPFN) * NewPageListCount);

			// Free all the cut-off pages.
			for (size_t i = NewPageListCount; i < Ext->PageListCount; i++)
			{
				if (Ext->PageList[i] != PFN_INVALID) {
					MmFreePhysicalPage(Ext->PageList[i]);
				}
			}

			MmFreePool(Ext->PageList);
		}
		else
		{
			memset(NewPageList, 0xFF, sizeof(MMPFN) * NewPageListCount);
		}

		Ext->PageList = NewPageList;
		Ext->PageListCount = NewPageListCount;
	}

	KeReleaseMutex(&Ext->Lock);
	return STATUS_SUCCESS;
}

typedef union
{
	struct
	{
	#ifdef IS_64_BIT
		uint64_t Pointer : 48;
		uint64_t FileIndex : 16;
	#else
		uint64_t Pointer : 32;
		uint64_t FileIndex : 32;
	#endif
	}
	PACKED;

	uint64_t Offset;
}
TMPFS_OFFSET;

BSTATUS TmpReadDir(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, uint64_t Offset, uint64_t Version, PIO_DIRECTORY_ENTRY Entry)
{
	PFCB Fcb = FileObject->Fcb;
	PREP_EXT;

	if (Fcb->FileType != FILE_TYPE_DIRECTORY)
		return STATUS_NOT_A_DIRECTORY;

	BSTATUS Status = STATUS_SUCCESS;

	Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	TMPFS_OFFSET TOffset;
	TOffset.Offset = Offset;

	if (Version != Ext->Version || Version == 0 || Offset == 0)
	{
		Version = Ext->Version;

		// Retrack the pointer.
		PLIST_ENTRY Entry = Ext->ChildrenListHead.Flink;
		for (unsigned i = 0; i < TOffset.FileIndex; i++)
		{
			Entry = Entry->Flink;
			if (Entry == &Ext->ChildrenListHead)
			{
				// Reached end.
				KeReleaseMutex(&Ext->Lock);
				return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);
			}
		}

		TOffset.Pointer = (uint64_t) Entry;
	}

	// Version is the same.
#ifdef IS_64_BIT
	if (TOffset.Pointer == 0xFFFFFFFFFFFF)
#else
	if (TOffset.Pointer == 0xFFFFFFFF)
#endif
	{
		KeReleaseMutex(&Ext->Lock);
		return IOSB_STATUS(Iosb, STATUS_END_OF_FILE);
	}

	PLIST_ENTRY DirListEntry;
#ifdef IS_64_BIT
	DirListEntry = (PLIST_ENTRY)(0xFFFF000000000000 | TOffset.Pointer);
#else
	DirListEntry = (PLIST_ENTRY) TOffset.Pointer;
#endif

	PTMPFS_DIR_ENTRY DirEntry = CONTAINING_RECORD(DirListEntry, TMPFS_DIR_ENTRY, ListEntry);
	ASSERT(DirEntry->ParentFcb == Fcb);

	// Prepare the next data.
	PLIST_ENTRY NextEntry = DirListEntry->Flink;
	if (NextEntry == &Ext->ChildrenListHead)
	{
	#ifdef IS_64_BIT
		TOffset.Pointer = 0xFFFFFFFFFFFF;
		TOffset.FileIndex = 0xFFFF;
	#else
		TOffset.Pointer = 0xFFFFFFFF;
		TOffset.FileIndex = 0xFFFFFFFF;
	#endif
	}
	else
	{
		TOffset.Pointer = (uint64_t) NextEntry;
		TOffset.FileIndex++;
	}

	Iosb->ReadDir.NextOffset = TOffset.Offset;
	Iosb->ReadDir.Version = Ext->Version;

	PTMPFS_EXT ChildExt = EXT(DirEntry->Fcb);

	memcpy(Entry->Name, DirEntry->Name, IO_MAX_NAME);
	Entry->InodeNumber = ChildExt->InodeNumber;
	Entry->Type = DirEntry->Fcb->FileType;

	KeReleaseMutex(&Ext->Lock);
	return IOSB_STATUS(Iosb, STATUS_SUCCESS);
}

static bool TmpIsRequestedTypeValid(uint32_t CreateOptions, uint32_t FileType)
{
	uint32_t RequestedType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;

	if (RequestedType == FILE_TYPE_UNKNOWN)
		return true;

	return RequestedType == FileType;
}

BSTATUS TmpParseDir(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	const char* ParsePath,
	UNUSED int ParseLoopCount,
	PIO_PARSE_CONTEXT ParseContext
)
{
	BSTATUS Status;
	PFCB InitialFcb = FileObject->Fcb;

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

		if (!TmpIsRequestedTypeValid(CreateOptions, InitialFcb->FileType))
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
			Status = TmpResize(InitialFcb, ParseContext->AllocationSize);
			if (FAILED(Status))
			{
				DbgPrint("TmpParseDir: Failed to truncate file: %s", RtlGetStatusString(Status));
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

		TmpReferenceFcb(InitialFcb);
		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

	if (*ParsePath == '\0' || *ParsePath == OB_PATH_SEPARATOR)
	{
		if (!TmpIsRequestedTypeValid(CreateOptions, FILE_TYPE_DIRECTORY))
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
		TmpReferenceFcb(InitialFcb);
		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

	// This is a directory, so let's read it until we find something.
	PTMPFS_EXT Ext;

	Ext = EXT(InitialFcb);
	Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	bool IsLastPathComponent = true;

	for (const char* Ptr = ParsePath; *Ptr != 0; Ptr++)
	{
		if (*Ptr == OB_PATH_SEPARATOR) {
			IsLastPathComponent = false;
			break;
		}
	}

	for (PLIST_ENTRY ListEntry = Ext->ChildrenListHead.Flink;
		ListEntry != &Ext->ChildrenListHead;
		ListEntry = ListEntry->Flink)
	{
		PTMPFS_DIR_ENTRY DirEntry = CONTAINING_RECORD(ListEntry, TMPFS_DIR_ENTRY, ListEntry);

		size_t Match = ObMatchPathName(DirEntry->Name, ParsePath);
		if (!Match)
			continue;

		PFCB FcbToRemove = NULL;

		// If we're trying to supersede, check what exactly we're trying to supersede and whether
		// this is the last path component.
		if (CreateDisposition == IO_SUPERSEDE && IsLastPathComponent)
		{
			if (DirEntry->Fcb->FileType == FILE_TYPE_DIRECTORY)
			{
				// Supersedure cannot happen.
				KeReleaseMutex(&Ext->Lock);
				return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
			}

			// Swap the FCB in place, the old FCB will be dereferenced and deleted on close.
			uint32_t FileType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;
			if (FileType == FILE_TYPE_UNKNOWN)
				FileType = FILE_TYPE_FILE;

			PFCB NewFcb;
			Status = TmpCreateFcb(
				&NewFcb,
				NULL, // InitialAddress
				ParseContext->AllocationSize,
				FileType,
				NULL, // ParentFcb
				NULL  // Name
			);

			if (FAILED(Status))
			{
				DbgPrint(
					"TmpParseDir: Supersedure of path '%s' failed: %s",
					ParsePath,
					RtlGetStatusString(Status)
				);
				KeReleaseMutex(&Ext->Lock);
				return IOSB_STATUS(Iosb, Status);
			}

			// Dereference the old FCB and put the new FCB in its place.
			FcbToRemove = DirEntry->Fcb;
			DirEntry->Fcb = NewFcb;
			TmpAddLink(NewFcb);
			Iosb->ParseDir.ResultCode = IO_FILE_SUPERSEDED;
		}
		else
		{
			TmpReferenceFcb(DirEntry->Fcb);
		}

		// Path name matched, so return the new FCB.
		ASSERT(DirEntry->ParentFcb == InitialFcb);

		Iosb->ParseDir.FoundFcb = DirEntry->Fcb;
		Iosb->ParseDir.ReparsePath = ParsePath + Match;
		KeReleaseMutex(&Ext->Lock);

		if (FcbToRemove)
		{
			TmpRemoveLink(FcbToRemove);
			TmpDereferenceFcb(FcbToRemove);
		}

		return IOSB_STATUS(Iosb, STATUS_SUCCESS);
	}

	// Not found.  Create it if needed.
	if (CreateDisposition != IO_CREATE &&
		CreateDisposition != IO_CREATE_OR_OPEN &&
		CreateDisposition != IO_TRUNCATE_OR_CREATE &&
		CreateDisposition != IO_SUPERSEDE)
	{
		KeReleaseMutex(&Ext->Lock);
		return IOSB_STATUS(Iosb, STATUS_NAME_NOT_FOUND);
	}

	// If this is not the last path component, DON'T create it.
	if (!IsLastPathComponent)
	{
		KeReleaseMutex(&Ext->Lock);
		return IOSB_STATUS(Iosb, STATUS_NAME_NOT_FOUND);
	}

	uint32_t FileType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;
	if (FileType == FILE_TYPE_UNKNOWN)
		FileType = FILE_TYPE_FILE;

	PFCB NewFcb;
	Status = TmpCreateFcb(
		&NewFcb,
		NULL, // InitialAddress
		ParseContext->AllocationSize,
		FileType,
		InitialFcb,
		ParsePath
	);

	Iosb->ParseDir.FoundFcb = NewFcb;
	Iosb->ParseDir.ReparsePath = NULL;
	Iosb->ParseDir.ResultCode = IO_FILE_CREATED;
	KeReleaseMutex(&Ext->Lock);
	return IOSB_STATUS(Iosb, Status);
}

BSTATUS TmpRemoveDir(PFCB Fcb);

BSTATUS TmpUnlink(
	PFILE_OBJECT DirectoryObject,
	const char* Name,
	PFCB FcbForFileId,
	bool AllowRemoveDirectory
)
{
	PFCB ContainingFcb = DirectoryObject->Fcb;
	PTMPFS_EXT Ext = EXT(ContainingFcb);

	if (!Name && !FcbForFileId) {
		ASSERT(!"Invalid parameters for TmpUnlink.");
		return STATUS_INVALID_PARAMETER;
	}

	// NOTE: An FCB cannot transmute itself (i.e. become a directory from a non-directory).
	if (ContainingFcb->FileType != FILE_TYPE_DIRECTORY)
		return STATUS_NOT_A_DIRECTORY;

	BSTATUS Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	PTMPFS_DIR_ENTRY Target = NULL;

	for (PLIST_ENTRY ListEntry = Ext->ChildrenListHead.Flink;
		ListEntry != &Ext->ChildrenListHead;
		ListEntry = ListEntry->Flink)
	{
		PTMPFS_DIR_ENTRY DirEntry = CONTAINING_RECORD(ListEntry, TMPFS_DIR_ENTRY, ListEntry);

		if ((Name && strcmp(DirEntry->Name, Name) == 0) ||
			(FcbForFileId && EXT(DirEntry->Fcb)->InodeNumber == EXT(FcbForFileId)->InodeNumber))
		{
			Target = DirEntry;
			break;
		}
	}

	if (!Target)
	{
		KeReleaseMutex(&Ext->Lock);
		return STATUS_NAME_NOT_FOUND;
	}

	if (Target->Fcb->FileType == FILE_TYPE_DIRECTORY)
	{
		// The target is a directory, we may not be able to remove it using this call.
		if (AllowRemoveDirectory)
		{
			// TODO: refactor this to be more efficient.  We already have the link.
			KeReleaseMutex(&Ext->Lock);
			return TmpRemoveDir(Target->Fcb);
		}

		KeReleaseMutex(&Ext->Lock);
		return STATUS_IS_A_DIRECTORY;
	}

	RemoveEntryList(&Target->ListEntry);
	TmpDereferenceFcb(Target->ParentFcb);
	TmpDereferenceFcb(Target->Fcb);
	MmFreePool(Target);

	KeReleaseMutex(&Ext->Lock);
	return STATUS_SUCCESS;
}

BSTATUS TmpRemoveDir(PFCB Fcb)
{
	PREP_EXT;

	if (Fcb->FileType != FILE_TYPE_DIRECTORY)
		return STATUS_NOT_A_DIRECTORY;

	BSTATUS Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	// Check if this directory is parent-less (root directory).
	if (Ext->ParentEntry == NULL)
	{
		KeReleaseMutex(&Ext->Lock);
		return STATUS_DIRECTORY_NOT_EMPTY;
	}

	// Check if this directory has any entries other than "." or "..".
	PTMPFS_DIR_ENTRY DotEntry = NULL, DotDotEntry = NULL;

	for (PLIST_ENTRY ListEntry = Ext->ChildrenListHead.Flink;
		ListEntry != &Ext->ChildrenListHead;
		ListEntry = ListEntry->Flink)
	{
		PTMPFS_DIR_ENTRY DirEntry = CONTAINING_RECORD(ListEntry, TMPFS_DIR_ENTRY, ListEntry);

		if (strcmp(DirEntry->Name, ".") == 0 && !DotEntry)
		{
			DotEntry = DirEntry;
			continue;
		}

		if (strcmp(DirEntry->Name, "..") == 0 && !DotDotEntry)
		{
			DotDotEntry = DirEntry;
			continue;
		}

		// Neither "." nor "..", so directory not empty.
		KeReleaseMutex(&Ext->Lock);
		return STATUS_DIRECTORY_NOT_EMPTY;
	}

	if (!DotDotEntry || !DotEntry)
	{
		// This shouldn't be possible.
		DbgPrint("TmpRemoveDir: No dot or dot dot entry?!");
		KeReleaseMutex(&Ext->Lock);
		return STATUS_DIRECTORY_NOT_EMPTY;
	}

	PFCB ParentFcb = DotDotEntry->Fcb;
	PREP_EXT_PARENT;

	// This was checked above, because when the ".." entry redirects to the same FCB,
	// this directory has no parent.
	ASSERT(ParentFcb != Fcb);

	Status = KeWaitForSingleObject(&ParentExt->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
	{
		DbgPrint("TmpRemoveDir: Failed to acquire parent mutex: %s (%d)", RtlGetStatusString(Status), Status);
		KeReleaseMutex(&Ext->Lock);
		return Status;
	}

	// Remove the link counts.
	TmpRemoveLink(ParentFcb); // for the ".." entry
	TmpRemoveLink(Fcb); // for the "." entry
	TmpRemoveLink(Fcb); // for the entry into the parentfcb

	// Remove the parent's entry.
	RemoveEntryList(&Ext->ParentEntry->ListEntry);
	TmpDereferenceFcb(Ext->ParentEntry->ParentFcb);
	TmpDereferenceFcb(Ext->ParentEntry->Fcb);
	MmFreePool(Ext->ParentEntry);
	Ext->ParentEntry = NULL;

	// Free our entries.
	TmpDereferenceFcb(DotEntry->ParentFcb);
	TmpDereferenceFcb(DotEntry->Fcb);
	TmpDereferenceFcb(DotDotEntry->ParentFcb);
	TmpDereferenceFcb(DotDotEntry->Fcb);
	MmFreePool(DotEntry);
	MmFreePool(DotDotEntry);

	KeReleaseMutex(&ParentExt->Lock);
	KeReleaseMutex(&Ext->Lock);
	return STATUS_SUCCESS;
}

BSTATUS TmpMakeHardLink(PFILE_OBJECT DirectoryObject, const char* NewName, PFCB DestFcb)
{
	PFCB Fcb = DirectoryObject->Fcb;
	if (DestFcb->FileType == FILE_TYPE_DIRECTORY)
		return STATUS_IS_A_DIRECTORY;

	PREP_EXT;
	if (Fcb->FileType != FILE_TYPE_DIRECTORY)
		return STATUS_NOT_A_DIRECTORY;

	PTMPFS_DIR_ENTRY DirEntry = MmAllocatePool(POOL_NONPAGED, sizeof(TMPFS_DIR_ENTRY));
	if (!DirEntry)
		return STATUS_INSUFFICIENT_MEMORY;

	BSTATUS Status = KeWaitForSingleObject(&Ext->Lock, true, TMPFS_TIMEOUT, KeGetPreviousMode());
	if (FAILED(Status))
	{
		MmFreePool(DirEntry);
		return Status;
	}

	DirEntry->ParentFcb = Fcb;
	DirEntry->Fcb = DestFcb;
	TmpReferenceFcb(DirEntry->ParentFcb);
	TmpReferenceFcb(DirEntry->Fcb);

	size_t Size = strlen(NewName);
	if (Size > IO_MAX_NAME - 1)
		Size = IO_MAX_NAME - 1;

	memset(DirEntry->Name, 0, IO_MAX_NAME);
	memcpy(DirEntry->Name, NewName, Size);
	DirEntry->Name[Size] = 0;

	InsertTailList(&Ext->ChildrenListHead, &DirEntry->ListEntry);

	TmpAddLink(DestFcb);

	KeReleaseMutex(&Ext->Lock);
	return STATUS_SUCCESS;
}

void TmpOnDeleteObjectFcb(PFCB Fcb, UNUSED PFILE_OBJECT FileObject)
{
	TmpPurgeViewsForDeletedFileIfNeeded(Fcb);
}

BSTATUS TmpTouchFcb(UNUSED PFCB Fcb, UNUSED bool IsWrite)
{
	// TODO: Set modification/access time...
	return STATUS_SUCCESS;
}

IO_DISPATCH_TABLE TmpDispatchTable =
{
	// Flags
	// FileSystemListEntry
	// Mount
	// CreateObject
	.DeleteObject = TmpOnDeleteObjectFcb,
	.Reference = TmpReferenceFcb,
	.Dereference = TmpDereferenceFcb,
	.Seekable = TmpFileSeekable,
	// Open
	// Close
	.Read = TmpRead,
	.Write = TmpWrite,
	// OpenDir
	// CloseDir
	.ReadDir = TmpReadDir,
	.ParseDir = TmpParseDir,
	.Resize = TmpResize,
	.MakeHardLink = TmpMakeHardLink,
	.Unlink = TmpUnlink,
	// TODO: IoControl
	// TODO: ChangeMode
	// TODO: ChangeTime
	.Touch = TmpTouchFcb,
	.BackingMemory = TmpBackingMemory,
	// TODO: GetAlignmentInfo
	// TODO: FlushMetadata
};

// ** Done with FCB dispatch functions **

BSTATUS TmpCreateFcb(PFCB* OutFcb, void* InitialAddress, uint64_t InitialLength, uint8_t FileType, PFCB ParentFcb, const char* Name)
{
	BSTATUS Status = STATUS_SUCCESS;
	PFCB Fcb = IoAllocateFcb(&TmpfsMarker, &TmpDispatchTable, sizeof(TMPFS_EXT), true);
	if (!Fcb)
		return STATUS_INSUFFICIENT_MEMORY;

	Fcb->FileType = FileType;
	Fcb->FileLength = InitialLength;

	PREP_EXT;
	KeInitializeMutex(&Ext->Lock, TMPFS_MUTEX_LEVEL);
	Ext->ReferenceCount = 1;
	Ext->LinkCount = 0;
	Ext->InitialAddress = InitialAddress;
	Ext->InitialLength = InitialLength;
	Ext->InodeNumber = AtAddFetch(NextTmpfsInodeNumber, 1);
	Ext->PageList = NULL;
	Ext->PageListCount = 0;
	Ext->Version = 1;

	InitializeListHead(&Ext->ChildrenListHead);

	// If there is a parent FCB, add this FCB to the parent.
	PTMPFS_DIR_ENTRY DirEntry = NULL;
	if (ParentFcb)
	{
		TmpReferenceFcb(ParentFcb);
		TmpReferenceFcb(Fcb);

		DirEntry = MmAllocatePool(POOL_NONPAGED, sizeof(TMPFS_DIR_ENTRY));
		if (!DirEntry)
		{
			TmpDereferenceFcb(ParentFcb);
			IoFreeFcb(Fcb);
			return STATUS_INSUFFICIENT_MEMORY;
		}

		DirEntry->ParentFcb = ParentFcb;
		DirEntry->Fcb = Fcb;

		strncpy(DirEntry->Name, Name, sizeof DirEntry->Name);
		DirEntry->Name[sizeof DirEntry->Name - 1] = 0;

		PREP_EXT_PARENT;
		Status = KeWaitForSingleObject(&ParentExt->Lock, false, TMPFS_TIMEOUT, MODE_KERNEL);
		ASSERT(SUCCEEDED(Status));

		InsertTailList(&ParentExt->ChildrenListHead, &DirEntry->ListEntry);
		ParentExt->Version++;

		TmpAddLink(Fcb);

		KeReleaseMutex(&ParentExt->Lock);
	}

	// If this is a directory, add the "." and ".." entries.
	if (FileType == FILE_TYPE_DIRECTORY)
	{
		Ext->ParentEntry = DirEntry;

		PTMPFS_DIR_ENTRY DotDirEntry, DotDotDirEntry;

		DotDirEntry = MmAllocatePool(POOL_NONPAGED, sizeof(TMPFS_DIR_ENTRY));
		DotDotDirEntry = MmAllocatePool(POOL_NONPAGED, sizeof(TMPFS_DIR_ENTRY));

		if (!DotDirEntry || !DotDotDirEntry)
		{
			if (DotDirEntry) MmFreePool(DotDirEntry);
			if (DotDotDirEntry) MmFreePool(DotDotDirEntry);

			if (ParentFcb)
			{
				RemoveEntryList(&DirEntry->ListEntry);
				MmFreePool(DirEntry);
				TmpDereferenceFcb(ParentFcb);
			}

			IoFreeFcb(Fcb);
			return STATUS_INSUFFICIENT_MEMORY;
		}

		strcpy(DotDirEntry->Name, ".");
		strcpy(DotDotDirEntry->Name, "..");

		// Both entries belong to this FCB.
		DotDirEntry->ParentFcb = Fcb;
		DotDotDirEntry->ParentFcb = Fcb;
		DotDirEntry->Fcb = Fcb;
		DotDotDirEntry->Fcb = ParentFcb ? ParentFcb : Fcb;

		InsertTailList(&Ext->ChildrenListHead, &DotDirEntry->ListEntry);
		InsertTailList(&Ext->ChildrenListHead, &DotDotDirEntry->ListEntry);

		TmpAddLink(Fcb);
		TmpAddLink(ParentFcb ? ParentFcb : Fcb);

		// Add references to all of them.
		TmpReferenceFcb(DotDirEntry->ParentFcb);
		TmpReferenceFcb(DotDotDirEntry->ParentFcb);
		TmpReferenceFcb(DotDirEntry->Fcb);
		TmpReferenceFcb(DotDotDirEntry->Fcb);
	}

	*OutFcb = Fcb;
	return Status;
}

BSTATUS TmpCreateFile(PFILE_OBJECT* OutFileObject, void* InitialAddress, uint64_t InitialLength, uint8_t FileType, PFCB ParentFcb, const char* Name)
{
	PFCB Fcb;
	BSTATUS Status;

	Status = TmpCreateFcb(&Fcb, InitialAddress, InitialLength, FileType, ParentFcb, Name);
	if (FAILED(Status))
	{
		return Status;
	}

	// Create a file object for it.
	PFILE_OBJECT FileObject;
	Status = IoCreateFileObject(Fcb, &FileObject, 0);
	if (FAILED(Status))
	{
		// NOTE: The file will have been created, but no file object.
		TmpDereferenceFcb(Fcb);
		return Status;
	}

	*OutFileObject = FileObject;
	return Status;
}
