/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	io/rdwr.c

Abstract:
	This module implements the read and write functions
	for the I/O manager.

Author:
	iProgramInCpp - 1 July 2024
***/
#include "iop.h"
#include <cc.h>

//
// Clear the modified state on pages when writing them back.
//
// This flag can be disabled at some point to debug data loss, but it should
// be enabled by default.  It reduces needless I/O.
//
// The order of operations for a flush (while the page is in memory) is as follows:
//
// * Read the PTEs, flush the DIRTY state of the PTE to the PFDBE of each page frame
//   (or WRITABLE state for platforms without a hardware dirty bit) and reset its
//   flag to zero.  Then, do a TLB shootdown to make sure the DIRTY bit gets updated
//   again.
//
//   NOTE: Between the time where we clear the dirty bit and when we do the TLB
//   shootdown, it's possible that the page is still being written to, but the
//   dirty bit will remain switched off.  There will be an additional mutex acquired
//   to prevent this race condition.
//
// * When flushing, clear the modified bit, and start writing the page. (If the I/O
//   operation fails, then restore the modified bit (TODO: and report this to the
//   user.))
//
//   NOTE: Between the time that the modified bit is cleared, and the time that
//   the page is actually written to disk, the page could still be written to in
//   memory.  This is fine, because the process will signal the DIRTY/WRITABLE
//   state in the PTE, so on an additional flush, this process will repeat and
//   any potential errors would self-correct.
//
#define IO_CLEAR_MODIFIED_PAGE_ON_WRITE

// TODO: Move this mutex to a per-view or per-file-object space.
extern KMUTEX MmModifiedStateFlushMutex;

enum
{
	IO_OP_READ,
	IO_OP_WRITE
};

#define IO_IS_WRITE(op) ((op) == IO_OP_WRITE)

static BSTATUS IopTouchFile(PFCB Fcb, int IoType)
{
	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;

	if (!Dispatch->Touch)
		return STATUS_UNSUPPORTED_FUNCTION;

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = Dispatch->Touch(Fcb, IO_IS_WRITE(IoType));
	KeSetAddressMode(Mode);
	return Status;
}

static size_t IopGetAlignmentInfo(PFCB Fcb)
{
	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;

	// As noted in include/io/dispatch.h, if the method isn't implemented, a default
	// alignment of 1 is assumed.
	if (!Dispatch->GetAlignmentInfo)
		return 1;

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	uint64_t Info = Dispatch->GetAlignmentInfo(Fcb);
	KeSetAddressMode(Mode);
	return Info;
}

static BSTATUS IopReadFileLocked(PIO_STATUS_BLOCK Iosb, PFCB Fcb, PMDL Mdl, uint32_t Flags, uint64_t Offset)
{
	// The file control block is locked.
	ASSERT(Fcb);
	ASSERT(Fcb->DispatchTable);

	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;

	IO_READ_METHOD ReadMethod = Dispatch->Read;
	if (!ReadMethod)
		return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = ReadMethod(Iosb, Fcb, Offset, Mdl, Flags);
	KeSetAddressMode(Mode);
	return Status;
}

static BSTATUS IopWriteFileLocked(PIO_STATUS_BLOCK Iosb, PFCB Fcb, PMDL Mdl, uint32_t Flags, uint64_t Offset)
{
	// The file control block is locked.
	ASSERT(Fcb);
	ASSERT(Fcb->DispatchTable);

	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;

	IO_WRITE_METHOD WriteMethod = Dispatch->Write;
	if (!WriteMethod)
		return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = WriteMethod(Iosb, Fcb, Offset, Mdl, Flags);
	KeSetAddressMode(Mode);
	return Status;
}

// NOTE: Must have the FCB's rwlock acquired exclusive!
static BSTATUS IopSetFileSize(PFCB Fcb, uint64_t NewFileSize)
{
	if (!Fcb->DispatchTable->Resize)
		return STATUS_UNSUPPORTED_FUNCTION;

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = Fcb->DispatchTable->Resize(Fcb, NewFileSize);
	KeSetAddressMode(Mode);
	return Status;
}

BSTATUS IoFlushMetadataFile(PFILE_OBJECT FileObject)
{
	IO_FLUSH_META_METHOD FlushMetadata = FileObject->Fcb->DispatchTable->FlushMetadata;

	if (!FlushMetadata)
	{
		DbgPrint("Warning: IoFlushMetadataFile is not implemented for FCB %p, but just returning success", FileObject->Fcb);
		return STATUS_SUCCESS;
	}

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = FlushMetadata(FileObject->Fcb);
	KeSetAddressMode(Mode);
	return Status;
}

static BSTATUS IopReadFile2(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, PMDL Mdl, uint32_t Flags, uint64_t Offset, bool Cached, uint64_t* OutFileSize)
{
	BSTATUS Status;
	ASSERT(FileObject);

	PFCB Fcb = FileObject->Fcb;
	ASSERT(Fcb);
	ASSERT(Fcb->DispatchTable);

	Iosb->BytesRead = 0;

	bool IsSeekable = IoIsSeekable(Fcb);
	size_t ByteCount = Mdl->ByteCount;

	// Check for an overflow.
	if (ByteCount + Offset < ByteCount || ByteCount + Offset < Offset)
		return STATUS_INVALID_PARAMETER;

	if (LIKELY(!(Flags & (IO_RW_BYPASS_TYPE_CHECK | IO_RW_PAGING))))
	{
		if (Fcb->FileType == FILE_TYPE_DIRECTORY)
			return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
		else if (!IoIsReadWritableFileType(Fcb->FileType))
			return IOSB_STATUS(Iosb, STATUS_TYPE_MISMATCH);
	}

	// Check if we may perform cached reads.
	if (!IsSeekable)
	{
		Cached = false;
		*OutFileSize = 0;
	}
	else
	{
		// Seekable, so check for the file's length.
		//
		// N.B.  There is a possible race condition where, while the file is
		// being expanded, this value might be stale.  However, I don't think
		// that really matters here.
		uint64_t FileSize = Fcb->FileLength;
		*OutFileSize = FileSize;

		// Ensure a cap over the size of the file.
		if (Offset >= FileSize)
		{
			// Trying to read way out of the bounds of the file, so just return zero.
			Iosb->BytesRead = 0;
			return IOSB_STATUS(Iosb, STATUS_SUCCESS);
		}

		if (ByteCount + Offset >= FileSize)
			ByteCount = FileSize - Offset;
	}

	KPROCESSOR_MODE OldMode = KeSetAddressMode(MODE_KERNEL);

	// If we may use caching, use the cache.
	if (Cached)
	{
		Status = CcReadFileMdl(FileObject, Offset, Mdl, 0, Mdl->ByteCount, Iosb);
		KeSetAddressMode(OldMode);
		return Status;
	}

	Flags &= ~IO_RW_LOCKEDEXCLUSIVE;

	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;
	if (Dispatch->Flags & DISPATCH_FLAG_EXCLUSIVE)
	{
		Flags |= IO_RW_LOCKEDEXCLUSIVE;
		Status = IoLockFcbExclusive(Fcb);
	}
	else
	{
		Status = IoLockFcbShared(Fcb);
	}

	if (FAILED(Status))
	{
		KeSetAddressMode(OldMode);
		return IOSB_STATUS(Iosb, Status);
	}

	Status = IopReadFileLocked(Iosb, Fcb, Mdl, Flags, Offset);

	*OutFileSize = Fcb->FileLength;

	IoUnlockFcb(Fcb);

	if (Status == STATUS_SUCCESS)
	{
		// NOTE: Dropping status here.  It is not important whether or not the file
		// was touched successfully after the operation was performed on it -- it's
		// not considered important.
		//
		// The reason IopTouchFile returns a status is to implement a call called
		// OSTouchFile which calls this underneath.
		(void) IopTouchFile(Fcb, IO_OP_READ);
	}

	KeSetAddressMode(OldMode);
	return Status;
}

static BSTATUS IopWriteFile2(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, PMDL Mdl, uint32_t Flags, uint64_t Offset, bool Cached, uint64_t* OutFileSize)
{
	BSTATUS Status;
	ASSERT(FileObject);

	PFCB Fcb = FileObject->Fcb;
	ASSERT(Fcb);
	ASSERT(Fcb->DispatchTable);

	PIO_DISPATCH_TABLE Dispatch = Fcb->DispatchTable;

	// Check if we even support writing in the first place.
	if (!Dispatch->Write)
		return IOSB_STATUS(Iosb, STATUS_UNSUPPORTED_FUNCTION);

	if (LIKELY(!(Flags & (IO_RW_BYPASS_TYPE_CHECK | IO_RW_PAGING))))
	{
		if (Fcb->FileType == FILE_TYPE_DIRECTORY)
			return IOSB_STATUS(Iosb, STATUS_IS_A_DIRECTORY);
		else if (!IoIsReadWritableFileType(Fcb->FileType))
			return IOSB_STATUS(Iosb, STATUS_TYPE_MISMATCH);
	}

	Flags &= ~IO_RW_LOCKEDEXCLUSIVE;

	Iosb->BytesWritten = 0;

	bool IsSeekable = IoIsSeekable(Fcb);
	size_t ByteCount = Mdl->ByteCount;

	// Check for an overflow.
	if (ByteCount + Offset < ByteCount || ByteCount + Offset < Offset)
		return STATUS_INVALID_PARAMETER;

	// Check if we may perform cached reads.
	if (!IsSeekable)
		Cached = false;

	uint64_t EndOffset = Offset + Mdl->ByteCount;

	// If the capability flags demand an exclusive lock.
	if (Dispatch->Flags & DISPATCH_FLAG_EXCLUSIVE)
	{
		Status = IoLockFcbExclusive(Fcb);

		if (FAILED(Status))
			return IOSB_STATUS(Iosb, Status);

		Flags |= IO_RW_LOCKEDEXCLUSIVE;
	}
	// Check if the file needs to be expanded at all.
	//
	// This check is not performed atomically at all.  Frankly, if a truncation of the file
	// happened at this point, this shouldn't matter.  The data would be lost regardless of
	// if the truncation happened a) in the middle of the write function, or b) after.
	//
	// If the truncation attempt happens in the middle of the write function, and we did
	// exclusively lock the FCB to check this, then the truncation would be delayed to after
	// this function succeeds.
	else if (!IsSeekable)
	{
		// Not seekable, therefore expansion is not possible.
		goto NoExpansion;
	}
	else if ((Flags & IO_RW_APPEND) || (EndOffset > Fcb->FileLength && !(Flags & IO_RW_PAGING)))
	{
		// Expansion required.  Acquire the lock, and expand.
		Status = IoLockFcbExclusive(Fcb);

		if (FAILED(Status))
		{
			IoUnlockFcb(Fcb);
			return IOSB_STATUS(Iosb, Status);
		}

		if (Flags & IO_RW_APPEND)
		{
			Offset = Fcb->FileLength;
			EndOffset = Offset + Mdl->ByteCount;
		}

		Status = IopSetFileSize(Fcb, EndOffset);

		// (Should we report the status here? Because it is possible this failed if
		// the disk ran out of space, for example, but do we want it to be returned
		// HERE or during the actual write?)
		if (FAILED(Status))
		{
			IoUnlockFcb(Fcb);
			return IOSB_STATUS(Iosb, Status);
		}

		Flags |= IO_RW_LOCKEDEXCLUSIVE;
	}
	else
	{
	NoExpansion:
		Status = IoLockFcbShared(Fcb);

		if (FAILED(Status))
			return IOSB_STATUS(Iosb, Status);
	}

	// Ensure that the offset and write size are within the (new) file length.
	if (IsSeekable)
	{
		uint64_t FileSize = Fcb->FileLength;
		*OutFileSize = FileSize;

		// Ensure a cap over the size of the file.
		if (Offset >= FileSize)
		{
			// Trying to read way out of the bounds of the file, so just return zero.
			Iosb->BytesRead = 0;
			IoUnlockFcb(Fcb);
			return IOSB_STATUS(Iosb, STATUS_SUCCESS);
		}

		if (ByteCount + Offset >= FileSize)
			ByteCount = FileSize - Offset;
	}
	else
	{
		*OutFileSize = 0;
	}

	KPROCESSOR_MODE OldMode = KeSetAddressMode(MODE_KERNEL);

	// If we may use caching, use the cache.
	if (Cached)
	{
		Status = CcWriteFileMdl(FileObject, Offset, Mdl, 0, ByteCount, Iosb);
		IoUnlockFcb(Fcb);
		KeSetAddressMode(OldMode);
		return Status;
	}

	if (FAILED(Status))
	{
		IoUnlockFcb(Fcb);
		KeSetAddressMode(OldMode);
		return IOSB_STATUS(Iosb, Status);
	}

	Status = IopWriteFileLocked(Iosb, Fcb, Mdl, Flags, Offset);

	IoUnlockFcb(Fcb);

	if (Status == STATUS_SUCCESS)
	{
		// NOTE: Dropping status here.  It is not important whether or not the file
		// was touched successfully after the operation was performed on it -- it's
		// not considered important.
		//
		// The reason IopTouchFile returns a status is to implement a call called
		// OSTouchFile which calls this underneath.
		(void) IopTouchFile(Fcb, IO_OP_WRITE);
	}

	KeSetAddressMode(OldMode);
	return Status;
}

static BSTATUS IopReadFile(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, PMDL Mdl, uint32_t Flags, uint64_t Offset, bool Cached, uint64_t* OutFileSize)
{
	BSTATUS Status;

	if (Flags & IO_RW_SHARED_FILE_OFFSET)
	{
		Status = KeWaitForSingleObject(&FileObject->FileOffsetMutex, true, TIMEOUT_INFINITE, KeGetPreviousMode());
		if (FAILED(Status))
			return Status;

		Offset = FileObject->CurrentFileOffset;
	}

	Status = IopReadFile2(Iosb, FileObject, Mdl, Flags, Offset, Cached, OutFileSize);

	if (Flags & IO_RW_SHARED_FILE_OFFSET)
	{
		FileObject->CurrentFileOffset += Iosb->BytesRead;
		KeReleaseMutex(&FileObject->FileOffsetMutex);
	}

	return Status;
}

static BSTATUS IopWriteFile(PIO_STATUS_BLOCK Iosb, PFILE_OBJECT FileObject, PMDL Mdl, uint32_t Flags, uint64_t Offset, bool Cached, uint64_t* OutFileSize)
{
	BSTATUS Status;

	if (Flags & IO_RW_SHARED_FILE_OFFSET)
	{
		Status = KeWaitForSingleObject(&FileObject->FileOffsetMutex, true, TIMEOUT_INFINITE, KeGetPreviousMode());
		if (FAILED(Status))
			return Status;

		Offset = FileObject->CurrentFileOffset;
	}

	Iosb->BytesWritten = 0;
	Status = IopWriteFile2(Iosb, FileObject, Mdl, Flags, Offset, Cached, OutFileSize);

	if (Flags & IO_RW_SHARED_FILE_OFFSET)
	{
		FileObject->CurrentFileOffset += Iosb->BytesRead;
		KeReleaseMutex(&FileObject->FileOffsetMutex);
	}

	return Status;
}

// This function is similar to IopWriteFile, except it completely bypasses the cache
// (which is why FileObject is necessary there)
//
// We get around this by creating a fake file object.  Because the only places the
// file object is checked is the cache check, and the append only check, this is safe.
//
// The file system driver doesn't see the file object nor are any Ob functions called
// on it.
BSTATUS IoPerformModifiedPageWrite(
	PFCB Fcb,
	MMPFN Pfn,
	uint64_t FileOffset
)
{
	BSTATUS Status;
	FILE_OBJECT File;
	MDL_ONEPAGE Mdl;
	IO_STATUS_BLOCK Iosb;

	uint64_t Unused;

	memset(&File, 0, sizeof File);
	File.Fcb = Fcb;

	//
	// Clear the modified state of this PFN here.
	//
	// If the PFN gets written to again, then eventually it will be set as modified again
	// and we'll be back here with the PFN.  In fact, it could happen even as soon as the
	// moment before we start writing, which is fine.
	//
#ifdef IO_CLEAR_MODIFIED_PAGE_ON_WRITE
	Status = KeWaitForSingleObject(&MmModifiedStateFlushMutex, false, TIMEOUT_INFINITE, MODE_KERNEL);
	ASSERT(SUCCEEDED(Status));

	// NOTE: In this function, we only need to acquire the lock for THIS modification.
	// The reason is that we need to serialize the "flush PTE dirty state to PFDBE, then
	// shoot down the TLB" phase.  Read the comment above for an explanation of why.
	MmClearModifiedPage(Pfn);

	KeReleaseMutex(&MmModifiedStateFlushMutex);
#endif

	if (Fcb->CacheInfo.ModBitmap)
	{
		ASSERT(FileOffset % PAGE_SIZE == 0);

		uint64_t BitsetAll = 0;
		uint64_t Bitset = IoGetModifiedMaskPerPageCacheInfo(
			&Fcb->CacheInfo,
			FileOffset / PAGE_SIZE,
			&BitsetAll
		);

		if (BitsetAll == Bitset)
			goto WriteAll;

		if (Bitset == 0)
		{
			DbgPrint(
				"Warning: IoPerformModifiedPageWrite was called on a block device, yet its "
				"modified state is zero!?"
			);

			return STATUS_SUCCESS;
		}

		uint64_t Current = 1;
		size_t SubOffset = 0, BlockSize = Fcb->CacheInfo.BlockSize;
		for (; SubOffset < PAGE_SIZE; Current <<= 1, SubOffset += BlockSize)
		{
			if (!(Bitset & Current))
				continue;

			MmInitializeSinglePageMdlEx(&Mdl, Pfn, SubOffset, BlockSize, 0);

			Status = IopWriteFile(
				&Iosb,
				&File,
				&Mdl.Base,
				IO_RW_PAGING,
				FileOffset + SubOffset,
				false,
				&Unused
			);

			MmFreeMdl(&Mdl.Base);

			if (IOFAILED(Status))
			{
				DbgPrint(
					"Warning: IoPerformModifiedPageWrite failed while partially flushing a block "
					"device: %s",
					RtlGetStatusString(Status)
				);
				MmSetModifiedPage(Pfn);
				return Status;
			}
		}

		return Status;
	}

WriteAll:
	MmInitializeSinglePageMdl(&Mdl, Pfn, 0);
	Status = IopWriteFile(&Iosb, &File, &Mdl.Base, IO_RW_PAGING, FileOffset, false, &Unused);
	MmFreeMdl(&Mdl.Base);

#ifdef IO_CLEAR_MODIFIED_PAGE_ON_WRITE
	if (IOFAILED(Status)) {
		MmSetModifiedPage(Pfn);
	}
#endif

	return Status;
}

BSTATUS IoPerformPagingRead(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	PMDL Mdl,
	uint64_t FileOffset
)
{
	ASSERT(FileObject->Fcb);

	uint64_t Unused;
	return IopReadFile(Iosb, FileObject, Mdl, IO_RW_PAGING, FileOffset, false, &Unused);
}

BSTATUS IoPerformOperationFileHandle(
	PIO_STATUS_BLOCK Iosb,
	HANDLE Handle,
	int IoType,
	PMDL Mdl,
	uint64_t FileOffset,
	uint32_t Flags,
	uint64_t* OutFileSize
)
{
	// NOTE: Parameters are trusted and are assumed to source from kernel mode.
	//
	// For user mode, OSReadFile and OSWriteFile (the system service routines calling
	// IoReadFile and IoWriteFile) will perform the necessary checks to ensure that
	// the operation is valid, and that the buffer and its length are mapped the entire
	// time by capturing the relevant pages using an MDL.

	BSTATUS Status;

	void* FileObjectV;
	Status = ObReferenceObjectByHandle(Handle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return IOSB_STATUS(Iosb, Status);

	PFILE_OBJECT FileObject = FileObjectV;

	if (IoType == IO_OP_READ)
		Status = IopReadFile(Iosb, FileObject, Mdl, Flags, FileOffset, true, OutFileSize);
	else
		Status = IopWriteFile(Iosb, FileObject, Mdl, Flags, FileOffset, true, OutFileSize);

	ObDereferenceObject(FileObject);

	// See the notes in include/io/dispatch.h.
	ASSERT(Iosb->Status == Status);

	return Status;
}

// Helpers to file objects without holding a handle to them.
BSTATUS IoReadFileMdl(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	PMDL Mdl,
	uint32_t Flags,
	uint64_t FileOffset,
	bool Cached
)
{
	uint64_t Unused;
	return IopReadFile(Iosb, FileObject, Mdl, Flags, FileOffset, Cached, &Unused);
}

BSTATUS IoWriteFileMdl(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	PMDL Mdl,
	uint32_t Flags,
	uint64_t FileOffset,
	bool Cached
)
{
	uint64_t Unused;
	return IopWriteFile(Iosb, FileObject, Mdl, Flags, FileOffset, Cached, &Unused);
}

BSTATUS IoReadFile(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	void* Buffer,
	size_t Size,
	uint32_t Flags,
	uint64_t FileOffset,
	bool Cached,
	bool TrustBuffer
)
{
	PMDL Mdl;
	BSTATUS Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, TrustBuffer ? MODE_KERNEL : KeGetPreviousMode(), true);

	if (!FAILED(Status))
	{
		Status = IoReadFileMdl(Iosb, FileObject, Mdl, Flags, FileOffset, Cached);
		MmFreeMdl(Mdl);
	}

	return Status;
}

BSTATUS IoWriteFile(
	PIO_STATUS_BLOCK Iosb,
	PFILE_OBJECT FileObject,
	const void* Buffer,
	size_t Size,
	uint32_t Flags,
	uint64_t FileOffset,
	bool Cached,
	bool TrustBuffer
)
{
	PMDL Mdl;
	BSTATUS Status = MmCreateMdl(&Mdl, (uintptr_t) Buffer, Size, TrustBuffer ? MODE_KERNEL : KeGetPreviousMode(), false);

	if (!FAILED(Status))
	{
		Status = IoWriteFileMdl(Iosb, FileObject, Mdl, Flags, FileOffset, Cached);
		MmFreeMdl(Mdl);
	}

	return Status;
}

BSTATUS IoDeviceIoControl(
	PFILE_OBJECT FileObject,
	int IoControlCode,
	void* InBuffer,
	size_t InBufferSize,
	void* OutBuffer,
	size_t OutBufferSize
)
{
	PFCB Fcb = FileObject->Fcb;
	IO_IO_CONTROL_METHOD IoControl = Fcb->DispatchTable->IoControl;

	if (!IoControl)
		return STATUS_UNSUPPORTED_FUNCTION;

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = IoControl(Fcb, IoControlCode, InBuffer, InBufferSize, OutBuffer, OutBufferSize);
	KeSetAddressMode(Mode);
	return Status;
}

BSTATUS IoMakeHardLink(
	PFILE_OBJECT DirectoryObject,
	const char* Name,
	PFILE_OBJECT ReferencedFileObject
)
{
	PFCB Fcb = DirectoryObject->Fcb;
	IO_MAKE_LINK_METHOD MakeHardLink = Fcb->DispatchTable->MakeHardLink;

	if (!MakeHardLink)
		return STATUS_UNSUPPORTED_FUNCTION;

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	BSTATUS Status = MakeHardLink(DirectoryObject, Name, ReferencedFileObject->Fcb);
	KeSetAddressMode(Mode);
	return Status;
}

BSTATUS IoSeekFile(PFILE_OBJECT FileObject, int64_t Offset, int Whence, uint64_t* NewOffset)
{
	BSTATUS Status = KeWaitForSingleObject(&FileObject->FileOffsetMutex, false, TIMEOUT_INFINITE, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	// You may not seek to anywhere but offset 0 (start of the directory).
	if (FileObject->Fcb->FileType == FILE_TYPE_DIRECTORY && Offset != 0 && Whence != IO_SEEK_SET)
	{
		KeReleaseMutex(&FileObject->FileOffsetMutex);
		return STATUS_INVALID_PARAMETER;
	}

	int64_t ResultOffset = 0;
	switch (Whence)
	{
		case IO_SEEK_CUR:
			ResultOffset = (int64_t)FileObject->CurrentFileOffset + Offset;
			break;

		case IO_SEEK_END:
			ResultOffset = (int64_t)FileObject->Fcb->FileLength + Offset;
			break;

		case IO_SEEK_SET:
			ResultOffset = Offset;
			break;
	}

	if (ResultOffset < 0) {
		Status = STATUS_INVALID_PARAMETER;
	}
	else {
		*NewOffset = FileObject->CurrentFileOffset = ResultOffset;
		FileObject->CurrentDirectoryVersion = 0;
	}

	KeReleaseMutex(&FileObject->FileOffsetMutex);
	return Status;
}

// TODO: There are several limitations in place:
// - the supporting device driver's max read size
// - the MDL has a max size of like 4MB
//
// Perhaps it's a good idea to restrict IoReadFile/IoWriteFile to like 1MB, and have these issue multiple calls down below.

// TODO: Reference the object by handle earlier, so that failure cases can be handled faster.

BSTATUS OSPerformOperationFileHandle(PIO_STATUS_BLOCK Iosb, HANDLE Handle, uint64_t ByteOffset, uintptr_t Buffer, size_t Length, uint32_t Flags, uint64_t* OutFileSize, int Operation)
{
	BSTATUS Status;

	Status = MmProbeAddress(Iosb, sizeof(*Iosb), true, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	Status = MmProbeAddress((void*) Buffer, Length, Operation != IO_OP_WRITE, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	// Allocate the MDL.
	PMDL Mdl = MmAllocateMdl(Buffer, Length);
	if (!Mdl)
		return STATUS_INSUFFICIENT_MEMORY;

	// Then probe and pin the pages.
	Status = MmProbeAndPinPagesMdl(Mdl, KeGetPreviousMode(), Operation != IO_OP_WRITE);
	if (FAILED(Status))
	{
		MmFreeMdl(Mdl);
		return Status;
	}

	// Finally, call the Io function.
	uint64_t OutFileSize2;
	IO_STATUS_BLOCK Iosb2;
	Status = IoPerformOperationFileHandle(&Iosb2, Handle, Operation, Mdl, ByteOffset, Flags, &OutFileSize2);

	// This unmaps and unpins the pages, and frees the MDL.
	MmFreeMdl(Mdl);

	// Copy the I/O status block to the caller.
	BSTATUS Status2 = MmSafeCopy(Iosb, &Iosb2, sizeof(IO_STATUS_BLOCK), KeGetPreviousMode(), true);
	if (FAILED(Status))
		return Status;

	if (OutFileSize)
	{
		if (FAILED(Status2))
			return Status2;

		// Copy the new file size.
		Status2 = MmSafeCopy(OutFileSize, &OutFileSize2, sizeof(uint64_t), KeGetPreviousMode(), true);
	}

	return Status2;
}


BSTATUS IopSetStatusCodeSafeIosb(PIO_STATUS_BLOCK Iosb, BSTATUS Status)
{
	if (!Iosb)
		return STATUS_SUCCESS;

	return MmSafeCopy(&Iosb->Status, &Status, sizeof(BSTATUS), KeGetPreviousMode(), true);
}

BSTATUS IoCreateFile(
	PHANDLE OutFileHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PIO_STATUS_BLOCK IoStatusBlock,
	uint32_t FileAttributes,
	uint64_t AllocationSize,
	uint32_t CreateDisposition,
	uint32_t CreateOptions,
	const char* TargetName,
	size_t TargetNameLength,
	bool TrustAttributesRegion
)
{
	BSTATUS Status;
	IO_PARSE_CONTEXT ParseContext;
	ParseContext.AllocationSize = AllocationSize;
	ParseContext.CreateDisposition = CreateDisposition;
	ParseContext.CreateOptions = CreateOptions;
	ParseContext.FileAttributes = FileAttributes;
	ParseContext.ResultCode = IO_FILE_NO_ACTION_TAKEN;
	ParseContext.TargetName = NULL;

	uint32_t RequestedType = CreateOptions & IO_FILE_TYPE_CREATE_MASK;
	if (RequestedType == FILE_TYPE_SYMBOLIC_LINK && (!TargetName || !TargetNameLength))
	{
		DbgPrint("OSCreateFile: Invalid parameter for TargetName/Length when creating a symbolic link");
		(void) IopSetStatusCodeSafeIosb(IoStatusBlock, STATUS_INVALID_PARAMETER);
		return STATUS_INVALID_PARAMETER;
	}
	else if (TargetName || TargetNameLength)
	{
		DbgPrint("OSCreateFile: Invalid parameter for TargetName/Length when creating a non-link");
		(void) IopSetStatusCodeSafeIosb(IoStatusBlock, STATUS_INVALID_PARAMETER);
		return STATUS_INVALID_PARAMETER;
	}

	char* TargetNameCopy = NULL;
	if (RequestedType == FILE_TYPE_SYMBOLIC_LINK)
	{
		TargetNameCopy = MmAllocatePool(POOL_PAGED, TargetNameLength + 1);
		if (!TargetNameCopy)
		{
			DbgPrint("OSCreateFile: Cannot allocate space for target name when creating a symbolic link");
			(void) IopSetStatusCodeSafeIosb(IoStatusBlock, STATUS_INSUFFICIENT_MEMORY);
			return STATUS_INSUFFICIENT_MEMORY;
		}

		Status = MmSafeCopy(TargetNameCopy, TargetName, TargetNameLength, KeGetPreviousMode(), false);
		if (FAILED(Status))
		{
			DbgPrint("OSCreateFile: Cannot copy memory for target name when creating a symbolic link: %s", RtlGetStatusString(Status));
			(void) IopSetStatusCodeSafeIosb(IoStatusBlock, Status);
			return Status;
		}

		ParseContext.TargetName = TargetNameCopy;
	}

	Status = ExOpenObjectUserCallEx(
		OutFileHandle,
		ObjectAttributes,
		IoFileType,
		&ParseContext,
		TrustAttributesRegion
	);

	if (TargetNameCopy) {
		MmFreePool(TargetNameCopy);
	}

	if (IoStatusBlock)
	{
		// Create an I/O status block to pass back to the caller.
		IO_STATUS_BLOCK SrcIosb;
		memset(&SrcIosb, 0, sizeof SrcIosb);
		SrcIosb.Status = Status;

		if (SUCCEEDED(Status)) {
			SrcIosb.CreateInformation = ParseContext.ResultCode;
		}

		BSTATUS NewStatus = MmSafeCopy(IoStatusBlock, &SrcIosb, sizeof(IO_STATUS_BLOCK), KeGetPreviousMode(), true);

		if (SUCCEEDED(Status))
			return NewStatus;
	}

	return Status;
}

BSTATUS IoSetLengthFile(PFILE_OBJECT FileObject, uint64_t NewLength, uint64_t* OldLength)
{
	BSTATUS Status;
	ASSERT(FileObject);

	PFCB Fcb = FileObject->Fcb;
	ASSERT(Fcb);
	ASSERT(Fcb->DispatchTable);

	Status = IoLockFcbExclusive(Fcb);

	if (FAILED(Status))
		return Status;

	*OldLength = Fcb->FileLength;
	Status = IopSetFileSize(Fcb, NewLength);

	IoUnlockFcb(Fcb);

	return Status;
}

// =========== User-facing API ===========

BSTATUS OSTouchFile(HANDLE Handle, bool IsWrite)
{
	BSTATUS Status;

	void* FileObjectV;
	Status = ObReferenceObjectByHandle(Handle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;

	Status = IopTouchFile(FileObject->Fcb, IsWrite ? IO_OP_WRITE : IO_OP_READ);

	ObDereferenceObject(FileObject);
	return Status;
}

BSTATUS OSSetLengthFile(HANDLE Handle, uint64_t* OldLength, uint64_t NewLength)
{
	BSTATUS Status;

	void* FileObjectV;
	Status = ObReferenceObjectByHandle(Handle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;
	uint64_t OldLength2 = 0;
	Status = IoSetLengthFile(FileObject, NewLength, &OldLength2);

	if (SUCCEEDED(Status) && OldLength != NULL)
	{
		Status = MmSafeCopy(OldLength, &OldLength2, sizeof(uint64_t), KeGetPreviousMode(), true);
	}

	ObDereferenceObject(FileObject);
	return Status;
}

BSTATUS OSGetAlignmentFile(HANDLE Handle, size_t* AlignmentOut)
{
	BSTATUS Status;

	void* FileObjectV;
	Status = ObReferenceObjectByHandle(Handle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;
	size_t Alignment = IopGetAlignmentInfo(FileObject->Fcb);

	Status = MmSafeCopy(AlignmentOut, &Alignment, sizeof(size_t), KeGetPreviousMode(), true);

	ObDereferenceObject(FileObject);
	return Status;
}

BSTATUS OSReadFile(PIO_STATUS_BLOCK Iosb, HANDLE Handle, uint64_t ByteOffset, void* Buffer, size_t Length, uint32_t Flags)
{
	if (KeGetPreviousMode() == MODE_USER)
		Flags &= ~IO_RW_USER_MODE_FORBIDDEN_FLAGS;

	return OSPerformOperationFileHandle(Iosb, Handle, ByteOffset, (uintptr_t) Buffer, Length, Flags, NULL, IO_OP_READ);
}

BSTATUS OSWriteFile(PIO_STATUS_BLOCK Iosb, HANDLE Handle, uint64_t ByteOffset, const void* Buffer, size_t Length, uint32_t Flags, uint64_t* OutFileSize)
{
	if (KeGetPreviousMode() == MODE_USER)
		Flags &= ~IO_RW_USER_MODE_FORBIDDEN_FLAGS;

	return OSPerformOperationFileHandle(Iosb, Handle, ByteOffset, (uintptr_t) Buffer, Length, Flags, OutFileSize, IO_OP_WRITE);
}

BSTATUS OSGetLengthFile(HANDLE FileHandle, uint64_t* OutLength)
{
	BSTATUS Status;
	void* FileObjectV;

	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;

	if (!IoIsSeekable(FileObject->Fcb))
	{
		ObDereferenceObject(FileObject);
		return STATUS_UNSUPPORTED_FUNCTION;
	}

	uint64_t Length = AtLoad(FileObject->Fcb->FileLength);
	ObDereferenceObject(FileObject);

	return MmSafeCopy(OutLength, &Length, sizeof(uint64_t), KeGetPreviousMode(), true);
}

BSTATUS OSFlushFileCache(HANDLE FileHandle)
{
	BSTATUS Status;
	void* FileObjectV;

	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	// Flush the metadata if needed, first.
	Status = IoFlushMetadataFile(FileObjectV);
	if (FAILED(Status))
	{
		DbgPrint("OSFlushFileCache: Failed to flush metadata for file: %s", RtlGetStatusString(Status));
		// TODO: do we bail here or flush what we can!?
		ObDereferenceObject(FileObjectV);
		return Status;
	}

	PFILE_OBJECT FileObject = FileObjectV;
	Status = MmFlushFileCache(FileObject->Fcb);
	if (FAILED(Status))
	{
		DbgPrint("OSFlushFileCache: Failed to flush data for file: %s", RtlGetStatusString(Status));
		DbgPrint("This could result in data loss unless the backing storage becomes available again.");
	}

	ObDereferenceObject(FileObjectV);
	return Status;
}

BSTATUS OSDeviceIoControl(
	HANDLE FileHandle,
	int IoControlCode,
	void* InBuffer,
	size_t InBufferSize,
	void* OutBuffer,
	size_t OutBufferSize
)
{
	BSTATUS Status;
	void* FileObjectV;

	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;

	uint8_t *InBufferCopy = NULL, *OutBufferCopy = NULL;

	if ((InBufferSize && !InBuffer) || (OutBufferSize && !OutBuffer))
		return STATUS_INVALID_PARAMETER;

	if (InBufferSize)
	{
		InBufferCopy = MmAllocatePool(POOL_PAGED, InBufferSize);
		if (!InBufferCopy)
		{
			Status = STATUS_INSUFFICIENT_MEMORY;
			goto EarlyExit;
		}

		Status = MmSafeCopy(InBufferCopy, InBuffer, InBufferSize, KeGetPreviousMode(), false);
		if (FAILED(Status))
			goto EarlyExit;
	}

	if (OutBufferSize)
	{
		OutBufferCopy = MmAllocatePool(POOL_PAGED, InBufferSize);
		if (!OutBufferCopy)
		{
			Status = STATUS_INSUFFICIENT_MEMORY;
			goto EarlyExit;
		}
	}

	// Do the actual I/O call now.
	Status = IoDeviceIoControl(
		FileObject,
		IoControlCode,
		InBufferCopy,
		InBufferSize,
		OutBufferCopy,
		OutBufferSize
	);
	if (FAILED(Status))
		goto EarlyExit;

	if (OutBufferSize)
		Status = MmSafeCopy(OutBuffer, OutBufferCopy, OutBufferSize, KeGetPreviousMode(), true);

EarlyExit:
	if (InBufferCopy)
		MmFreePool(InBufferCopy);
	if (OutBufferCopy)
		MmFreePool(OutBufferCopy);
	ObDereferenceObject(FileObject);
	return Status;
}

BSTATUS OSSeekFile(HANDLE FileHandle, int64_t Offset, int Whence, uint64_t* OutNewOffset)
{
	if (Whence != IO_SEEK_CUR && Whence != IO_SEEK_SET && Whence != IO_SEEK_END)
		return STATUS_INVALID_PARAMETER;

	BSTATUS Status;
	void* FileObjectV;
	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;

	uint64_t OutNewOffset2 = 0;
	Status = IoSeekFile(FileObject, Offset, Whence, &OutNewOffset2);
	ObDereferenceObject(FileObject);

	if (!FAILED(Status) && OutNewOffset)
		Status = MmSafeCopy(OutNewOffset, &OutNewOffset2, sizeof(uint64_t), KeGetPreviousMode(), true);

	return STATUS_SUCCESS;
}

BSTATUS OSCreateFile(
	PHANDLE OutFileHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PIO_STATUS_BLOCK IoStatusBlock,
	uint32_t FileAttributes,
	uint64_t AllocationSize,
	uint32_t CreateDisposition,
	uint32_t CreateOptions,
	const char* TargetName,
	size_t TargetNameLength
)
{
	return IoCreateFile(
		OutFileHandle,
		ObjectAttributes,
		IoStatusBlock,
		FileAttributes,
		AllocationSize,
		CreateDisposition,
		CreateOptions,
		TargetName,
		TargetNameLength,
		false   // TrustAttributesRegion
	);
}

BSTATUS OSCreateFileCall(
	PHANDLE OutFileHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PIO_STATUS_BLOCK IoStatusBlock,
	uint32_t CreateDisposition,
	uint32_t CreateOptions,
	PCREATE_FILE_PARAMS ExtraParamsUser
)
{
	CREATE_FILE_PARAMS ExtraParams;
	if (!ExtraParamsUser)
	{
		ExtraParams.AllocationSize = 0;
		ExtraParams.TargetName = NULL;
		ExtraParams.TargetNameLength = 0;
		ExtraParams.FileAttributes = 0;
	}
	else
	{
		BSTATUS Status = MmSafeCopy(
			&ExtraParams,
			ExtraParamsUser,
			sizeof(CREATE_FILE_PARAMS),
			KeGetPreviousMode(),
			false
		);

		if (FAILED(Status))
			return Status;
	}

	return OSCreateFile(
		OutFileHandle,
		ObjectAttributes,
		IoStatusBlock,
		ExtraParams.FileAttributes,
		ExtraParams.AllocationSize,
		CreateDisposition,
		CreateOptions,
		ExtraParams.TargetName,
		ExtraParams.TargetNameLength
	);
}

#if 0

// TODO: Remove these system calls, they're vestigial.
BSTATUS OSOpenFile(PHANDLE OutFileHandle, POBJECT_ATTRIBUTES ObjectAttributes)
{
	return IoCreateFile2(
		OutFileHandle,
		ObjectAttributes,
		NULL,             // Iosb
		0,                // FileAttributes
		0,                // AllocationSize
		IO_OPEN,          // CreateDisposition
		IO_FILE_ANY_TYPE, // CreateOptions
		NULL,             // TargetName
		0,                // TargetNameLength
		false             // TrustAttributesRegion
	);
}

// Creates an empty file in a directory.
BSTATUS OSCreateFile(PHANDLE OutFileHandle, HANDLE DirectoryHandle, const char* FileName, size_t FileNameLength)
{
	OBJECT_ATTRIBUTES Attributes;
	memset(&Attributes, 0, sizeof Attributes);

	Attributes.RootDirectory = DirectoryHandle;
	Attributes.ObjectName = FileName;
	Attributes.ObjectNameLength = FileNameLength;
	Attributes.OpenFlags = 0;

	return IoCreateFile2(
		OutFileHandle,
		&Attributes,
		NULL,                 // Iosb
		0,                    // FileAttributes
		0,                    // AllocationSize
		IO_CREATE,            // CreateDisposition
		IO_FILE_REGULAR_FILE, // CreateOptions
		NULL,                 // TargetName
		0,                    // TargetNameLength
		true                  // TrustAttributesRegion
	);
}

// Creates an empty directory in a directory.
BSTATUS OSCreateDirectory(PHANDLE OutFileHandle, HANDLE DirectoryHandle, const char* FileName, size_t FileNameLength)
{
	OBJECT_ATTRIBUTES Attributes;
	memset(&Attributes, 0, sizeof Attributes);

	Attributes.RootDirectory = DirectoryHandle;
	Attributes.ObjectName = FileName;
	Attributes.ObjectNameLength = FileNameLength;
	Attributes.OpenFlags = 0;

	return IoCreateFile2(
		OutFileHandle,
		&Attributes,
		NULL,                   // Iosb
		0,                      // FileAttributes
		0,                      // AllocationSize
		IO_CREATE,              // CreateDisposition
		IO_FILE_DIRECTORY_FILE, // CreateOptions
		NULL,                   // TargetName
		0,                      // TargetNameLength
		true                    // TrustAttributesRegion
	);
}

// Creates a symbolic link in a directory.
BSTATUS OSCreateSymbolicLink(
	PHANDLE OutFileHandle,
	HANDLE DirectoryHandle,
	const char* FileName,
	size_t FileNameLength,
	const char* TargetName,
	size_t TargetNameLength
)
{
	OBJECT_ATTRIBUTES Attributes;
	memset(&Attributes, 0, sizeof Attributes);

	Attributes.RootDirectory = DirectoryHandle;
	Attributes.ObjectName = FileName;
	Attributes.ObjectNameLength = FileNameLength;
	Attributes.OpenFlags = 0;

	return IoCreateFile2(
		OutFileHandle,
		&Attributes,
		NULL,                  // Iosb
		0,                     // FileAttributes
		0,                     // AllocationSize
		IO_CREATE,             // CreateDisposition
		IO_FILE_SYMBOLIC_LINK, // CreateOptions
		TargetName,
		TargetNameLength,
		true                   // TrustAttributesRegion
	);
}

#endif

//
// Splits a path provided from an OBJECT_ATTRIBUTES structure.
//
// Example: IopSplitPathFromObjectAttributes(HandleToSomeDirectory, "dir1/dir2/dir3/test.txt")
// results in:
//
// - ObjectAttributes containing RootDirectory = HandleToSomeDirectory and
//   ObjectName = "dir1/dir2/dir3"
//
// - OutDirectoryName containing "dir1/dir2/dir3"
//
// - OutFileName containing "test.txt".
//
// - OutAllocatedBuffer contains the memory buffer that holds DirectoryName and FileName.  Must
//   be freed.
//
// Parameters:
//
// - InObjectAttributesUser: User-provided, untrusted, pointer to an OBJECT_ATTRIBUTES structure
//                           defining the current directory and the full path.
//
// - ObjectAttributes: Kernel-provided pointer to an OBJECT_ATTRIBUTES structure that will hold
//                     the current directory, as well as the leading path components.
//
// - OutDirectoryName: The path components leading to the actual file target.
//
// - OutFileName: The trailing file name.
//
static BSTATUS IopSplitPathFromObjectAttributes(
	POBJECT_ATTRIBUTES InObjectAttributesUser,
	POBJECT_ATTRIBUTES ObjectAttributes,
	const char** OutDirectoryName,
	const char** OutFileName,
	char** OutAllocatedBuffer
)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;
	const size_t MAX = (size_t) 0xFFFFFFFFFFFFFFFF;

	Status = MmSafeCopy(
		&Attributes,
		InObjectAttributesUser,
		sizeof(Attributes),
		KeGetPreviousMode(),
		false   // VerifyDest
	);

	if (FAILED(Status)) {
		DbgPrint("IopSplitPathFromObjectAttributes: Cannot copy object attributes: %s", RtlGetStatusString(Status));
		return Status;
	}

	if (Attributes.ObjectNameLength == 0) {
		return STATUS_INVALID_PARAMETER;
	}

	char* DirectoryPathBuffer = MmAllocatePool(POOL_PAGED, Attributes.ObjectNameLength + 1);
	if (!DirectoryPathBuffer) {
		DbgPrint("IopSplitPathFromObjectAttributes: Insufficient memory to allocate path buffer.");
		return STATUS_INSUFFICIENT_MEMORY;
	}

	Status = MmSafeCopy(
		DirectoryPathBuffer,
		Attributes.ObjectName,
		Attributes.ObjectNameLength,
		KeGetPreviousMode(),
		false   // VerifyDest
	);

	if (FAILED(Status)) {
		DbgPrint("IopSplitPathFromObjectAttributes: Cannot copy path buffer: %s", RtlGetStatusString(Status));
		return STATUS_INSUFFICIENT_MEMORY;
	}

	DirectoryPathBuffer[Attributes.ObjectNameLength] = 0;

	// Trim out any trailing slashes.
	for (size_t i = Attributes.ObjectNameLength - 1; i != MAX; i--)
	{
		if (DirectoryPathBuffer[i] != OB_PATH_SEPARATOR) {
			break;
		}
		DirectoryPathBuffer[i] = 0;
		Attributes.ObjectNameLength = i;
	}

	if (Attributes.ObjectNameLength == 0) {
		DbgPrint("IopSplitPathFromObjectAttributes: Empty path name after trimming slashes.");
		MmFreePool(DirectoryPathBuffer);
		return STATUS_INVALID_PARAMETER;
	}

	// Use the kernel-owned buffer now.
	Attributes.ObjectName = DirectoryPathBuffer;

	if (DirectoryPathBuffer[0] == '/') {
		Attributes.RootDirectory = HANDLE_NONE;
	}

	// Find where the directory path ends and where the actual file name starts.
	//
	// NOTE: If the first character is OB_PATH_SEPARATOR, and no separators have been found
	// since then, DirectoryName should be NULL and the root directory should be HANDLE_NONE.
	const char* DirectoryName = NULL;
	const char* FileName = Attributes.ObjectName;
	for (size_t i = Attributes.ObjectNameLength - 1; i != 0; i--)
	{
		if (DirectoryPathBuffer[i] == 0) {
			DbgPrint("IopSplitPathFromObjectAttributes: Path name contains zero.");
			MmFreePool(DirectoryPathBuffer);
			return STATUS_INVALID_PARAMETER;
		}

		if (DirectoryPathBuffer[i] == OB_PATH_SEPARATOR) {
			DirectoryPathBuffer[i] = 0;
			DirectoryName = DirectoryPathBuffer;
			FileName = &DirectoryPathBuffer[i + 1];
			break;
		}
	}

	Attributes.ObjectName = DirectoryName;
	Attributes.ObjectNameLength = DirectoryName ? strlen(DirectoryName) : 0;

	*OutAllocatedBuffer = DirectoryPathBuffer;
	*OutDirectoryName = DirectoryName;
	*OutFileName = FileName;
	memcpy(ObjectAttributes, &Attributes, sizeof Attributes);
	return STATUS_SUCCESS;
}

// Utility function to open a directory.
BSTATUS IopOpenDirectory(HANDLE RootDirectory, const char* DirectoryName, PFILE_OBJECT* OutDirectory)
{
	BSTATUS Status;
	IO_STATUS_BLOCK IoStatusBlock;

	if (DirectoryName != NULL && DirectoryName[0] != 0)
	{
		// There is a directory we need to look up.
		OBJECT_ATTRIBUTES Attributes;
		Attributes.ObjectName = DirectoryName;
		Attributes.ObjectNameLength = strlen(DirectoryName);
		Attributes.RootDirectory = RootDirectory;
		Attributes.OpenFlags = 0;

		HANDLE Handle;
		Status = OSCreateFile(
			&Handle,
			&Attributes,
			&IoStatusBlock,
			0,              // FileAttributes
			0,              // AllocationSize
			IO_OPEN,
			IO_FILE_DIRECTORY_FILE,
			NULL,           // TargetName
			0               // TargetNameLength
		);

		if (FAILED(Status))
		{
			DbgPrint("IopOpenDirectory: Cannot open directory '%s': %s", DirectoryName, RtlGetStatusString(Status));
			return Status;
		}

		// Use this handle as the current directory.
		Status = ObReferenceObjectByHandle(Handle, IoFileType, (void**) OutDirectory);
		OSClose(Handle);

		if (FAILED(Status)) {
			DbgPrint("IopOpenDirectory: Cannot reference object by handle (1): %s", RtlGetStatusString(Status));
		}

		return Status;
	}

	if (RootDirectory == HANDLE_NONE)
	{
		DbgPrint("IopOpenDirectory: No root directory and a single path component was specified...");
		return STATUS_INVALID_PARAMETER;
	}

	// Just reference the provided directory.
	Status = ObReferenceObjectByHandle(RootDirectory, IoFileType, (void**) OutDirectory);

	if (FAILED(Status)) {
		DbgPrint("IopOpenDirectory: Cannot reference object by handle (2): %s", RtlGetStatusString(Status));
	}

	return Status;
}

// Removes a file at a specified path.  Note that the path MUST NOT be null.
BSTATUS OSDeleteFile(POBJECT_ATTRIBUTES ObjectAttributes, uint32_t Flags)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;

	char* DirectoryPathBuffer = NULL;
	const char* DirectoryName;
	const char* FileName;

	Status = IopSplitPathFromObjectAttributes(
		ObjectAttributes,
		&Attributes,
		&DirectoryName,
		&FileName,
		&DirectoryPathBuffer
	);

	if (FAILED(Status)) {
		DbgPrint("OSDeleteFile: Cannot parse path: %s", RtlGetStatusString(Status));
		return Status;
	}

	PFILE_OBJECT RootDirectory = NULL;
	Status = IopOpenDirectory(Attributes.RootDirectory, DirectoryName, &RootDirectory);

	if (FAILED(Status))
	{
		DbgPrint("OSDeleteFile: Cannot resolve parent directory: %s", RtlGetStatusString(Status));
		MmFreePool(DirectoryPathBuffer);
		return Status;
	}

	// We have the root directory, request a deletion of the actual name
	PFCB Fcb = RootDirectory->Fcb;
	IO_UNLINK_METHOD UnlinkMethod = Fcb->DispatchTable->Unlink;
	if (!UnlinkMethod) {
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Fail;
	}

	bool AllowRemoveDirectory = true;
	if (Flags & IO_FORBID_DIRECTORY_DELETION) {
		AllowRemoveDirectory = false;
	}

	Status = IoLockFcbExclusive(Fcb);
	if (FAILED(Status)) {
		DbgPrint("OSDeleteFile: Failed to lock directory.");
		goto Fail;
	}

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	Status = UnlinkMethod(RootDirectory, FileName, NULL, AllowRemoveDirectory);
	KeSetAddressMode(Mode);

	IoUnlockFcb(Fcb);

	if (FAILED(Status)) {
		DbgPrint("OSDeleteFile: Failed to delete the file: %s.", RtlGetStatusString(Status));
	}

Fail:
	ObDereferenceObject(RootDirectory);
	MmFreePool(DirectoryPathBuffer);
	return Status;
}

// TODO: Implement support for overriding this default behavior at the file system level.
BSTATUS OSMoveFile(POBJECT_ATTRIBUTES SourcePathUser, POBJECT_ATTRIBUTES DestinationPathUser)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES SourcePath, DestinationPath;
	IO_PARSE_CONTEXT ParseContext;
	IO_STATUS_BLOCK IoStatusBlock;

	char *SourceDirectoryPathBuffer = NULL, *DestDirectoryPathBuffer = NULL;
	const char *SourceDirectoryName, *DestDirectoryName;
	const char *SourceFileName, *DestFileName;

	Status = IopSplitPathFromObjectAttributes(
		SourcePathUser,
		&SourcePath,
		&SourceDirectoryName,
		&SourceFileName,
		&SourceDirectoryPathBuffer
	);

	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: Failed to split old path: %s", RtlGetStatusString(Status));
		return Status;
	}

	Status = IopSplitPathFromObjectAttributes(
		DestinationPathUser,
		&DestinationPath,
		&DestDirectoryName,
		&DestFileName,
		&DestDirectoryPathBuffer
	);

	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: Failed to split new path: %s", RtlGetStatusString(Status));
		MmFreePool(SourceDirectoryPathBuffer);
		return Status;
	}

	// OK, now try to open both directories
	PFILE_OBJECT SourceDirectory, DestinationDirectory;
	Status = IopOpenDirectory(SourcePath.RootDirectory, SourceDirectoryName, &SourceDirectory);
	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: Failed to open source dir: %s", RtlGetStatusString(Status));
		MmFreePool(SourceDirectoryPathBuffer);
		MmFreePool(DestDirectoryPathBuffer);
		return Status;
	}

	Status = IopOpenDirectory(DestinationPath.RootDirectory, DestDirectoryName, &DestinationDirectory);
	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: Failed to open destination dir: %s", RtlGetStatusString(Status));
		ObDereferenceObject(SourceDirectory);
		MmFreePool(SourceDirectoryPathBuffer);
		MmFreePool(DestDirectoryPathBuffer);
		return Status;
	}

	PIO_DISPATCH_TABLE DispatchTable;
	IO_PARSE_DIR_METHOD ParseDir;
	IO_MAKE_LINK_METHOD MakeHardLink;
	IO_UNLINK_METHOD Unlink;
	PFCB TargetFcb;
	PFCB AcquireFirst, AcquireSecond;
	KPROCESSOR_MODE Mode;

	// If the directories are in different file systems...
	DispatchTable = SourceDirectory->Fcb->DispatchTable;
	if (SourceDirectory->Fcb->UniqueFSID != DestinationDirectory->Fcb->UniqueFSID ||
		SourceDirectory->Fcb->DispatchTable != DestinationDirectory->Fcb->DispatchTable)
	{
		Status = STATUS_NOT_SAME_DEVICE;
		goto Failure;
	}

	ParseDir = DispatchTable->ParseDir;
	MakeHardLink = DispatchTable->MakeHardLink;
	Unlink = DispatchTable->Unlink;

	if (!ParseDir || !MakeHardLink || !Unlink)
	{
		DbgPrint("OSMoveFile: The filesystem doesn't support ParseDir, MakeHardLink or Unlink.");
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Failure;
	}

	// OK, both directories have been opened.  Now, we create the target FCB.
	// TODO: Add a flag that says "Open any type, but don't resolve symbolic links."
	ParseContext.AllocationSize = 0;
	ParseContext.TargetName = NULL;
	ParseContext.FileAttributes = 0;
	ParseContext.CreateOptions = IO_FILE_ANY_TYPE;
	ParseContext.CreateDisposition = IO_OPEN;
	ParseContext.ResultCode = IO_FILE_NO_ACTION_TAKEN;

	// Define a globally-valid locking order to prevent deadlock.
	AcquireFirst = SourceDirectory->Fcb;
	AcquireSecond = DestinationDirectory->Fcb;

	if ((uintptr_t) AcquireFirst > (uintptr_t) AcquireSecond) {
		AcquireFirst = DestinationDirectory->Fcb;
		AcquireSecond = SourceDirectory->Fcb;
	}

	IoLockFcbExclusive(AcquireFirst);
	IoLockFcbExclusive(AcquireSecond);

	// This is the actual rename operation.
	//
	// STEP 1: Find the source file name.
	Mode = KeSetAddressMode(MODE_KERNEL);
	Status = ParseDir(
		&IoStatusBlock,
		SourceDirectory,
		SourceFileName,
		0,
		&ParseContext
	);
	KeSetAddressMode(Mode);

	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: ParseDir(%s) failed: %s", SourceFileName, RtlGetStatusString(Status));
		goto FailureUnlock;
	}

	TargetFcb = IoStatusBlock.ParseDir.FoundFcb;

	if (TargetFcb == NULL || TargetFcb->UniqueFSID != SourceDirectory->Fcb->UniqueFSID) {
		DbgPrint("OSMoveFile: TODO: Somehow, we got an FCB that doesn't belong to this file system");
		Status = STATUS_NOT_SAME_DEVICE;
		goto FailureDereference;
	}

	// STEP 2:  Create a link with the new name.
	//
	// TODO: On FAT, MakeLink will be unsupported by default, because cluster chains don't have
	// reference counts.  Look into enabling double-references temporarily.
	Mode = KeSetAddressMode(MODE_KERNEL);
	Status = MakeHardLink(
		DestinationDirectory,
		DestFileName,
		TargetFcb
	);
	KeSetAddressMode(Mode);

	if (FAILED(Status)) {
		DbgPrint("OSMoveFile: MakeLink(%s) failed: %s", DestFileName, RtlGetStatusString(Status));
		goto FailureDereference;
	}

	// STEP 3:  Delete the old link.
	Mode = KeSetAddressMode(MODE_KERNEL);
	Status = Unlink(
		SourceDirectory,
		SourceFileName,
		TargetFcb,
		false   // AllowRemoveDirectory
	);
	KeSetAddressMode(Mode);

	if (FAILED(Status))
	{
		DbgPrint("OSMoveFile: Unlink(%s) failed: %s", SourceFileName, RtlGetStatusString(Status));

		// TODO: Unlink the newly-created link if this failed without modifying the source directory.
	}

FailureDereference:
	IoDereferenceFcb(TargetFcb);

FailureUnlock:
	IoUnlockFcb(AcquireFirst);
	IoUnlockFcb(AcquireSecond);

Failure:
	ObDereferenceObject(SourceDirectory);
	ObDereferenceObject(DestinationDirectory);
	MmFreePool(SourceDirectoryPathBuffer);
	MmFreePool(DestDirectoryPathBuffer);
	return Status;
}

BSTATUS OSCreateLink(HANDLE FileHandle, POBJECT_ATTRIBUTES ObjectAttributes)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;

	char* DirectoryPathBuffer = NULL;
	const char* DirectoryName;
	const char* FileName;

	Status = IopSplitPathFromObjectAttributes(
		ObjectAttributes,
		&Attributes,
		&DirectoryName,
		&FileName,
		&DirectoryPathBuffer
	);

	if (FAILED(Status)) {
		DbgPrint("OSCreateLink: Cannot parse path: %s", RtlGetStatusString(Status));
		return Status;
	}

	PFILE_OBJECT RootDirectory = NULL;
	Status = IopOpenDirectory(Attributes.RootDirectory, DirectoryName, &RootDirectory);

	if (FAILED(Status))
	{
		DbgPrint("OSCreateLink: Cannot resolve parent directory: %s", RtlGetStatusString(Status));
		MmFreePool(DirectoryPathBuffer);
		return Status;
	}

	// We have the root directory, request a deletion of the actual name
	PFILE_OBJECT TargetFileObject;
	PFCB Fcb = RootDirectory->Fcb;
	IO_MAKE_LINK_METHOD MakeHardLink = Fcb->DispatchTable->MakeHardLink;
	if (!MakeHardLink) {
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Fail;
	}

	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, (void**) &TargetFileObject);
	if (FAILED(Status)) {
		DbgPrint("OSCreateLink: Cannot reference handle: %s", RtlGetStatusString(Status));
		goto Fail;
	}

	Status = IoLockFcbExclusive(Fcb);
	if (FAILED(Status)) {
		DbgPrint("OSDeleteFile: Failed to lock directory.");
		goto Fail2;
	}

	KPROCESSOR_MODE Mode = KeSetAddressMode(MODE_KERNEL);
	Status = MakeHardLink(RootDirectory, FileName, TargetFileObject->Fcb);
	KeSetAddressMode(Mode);

	IoUnlockFcb(Fcb);

	if (FAILED(Status)) {
		DbgPrint("OSCreateLink: Failed to create a link: %s.", RtlGetStatusString(Status));
	}

Fail2:
	ObDereferenceObject(TargetFileObject);
Fail:
	ObDereferenceObject(RootDirectory);
	MmFreePool(DirectoryPathBuffer);
	return Status;
}
