/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	io.c

Abstract:
	This module implements the device I/O functions for the
	zephyr2 multitouch controller driver.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 30 December 2026
***/
#include "z2.h"
#include <io.h>
#include <ioctl.h>

#define MTOUCH_PRIORITY_BOOST 10

typedef struct FCB_EXTENSION
{
	int Dummy;
}
FCB_EXTENSION, *PFCB_EXTENSION;

#define Extension(Fcb) ((PFCB_EXTENSION) Fcb->Extension)

static PDEVICE_OBJECT MtDeviceObject;
static PFCB_EXTENSION MtFcbExtension;

#define MT_PENDING_BUFFER_COUNT (256)

static IOCTL_POINTER_EVENT MtPendingBuffer[MT_PENDING_BUFFER_COUNT];
static uint16_t MtPendingReadHead;
static uint16_t MtPendingWriteHead;
static uint8_t MtPendingReadOffset;
static KSEMAPHORE MtPendingReadsSemaphore;
static FAST_MUTEX MtPendingBufferLock;

void MtAddPointerEvent(PIOCTL_POINTER_EVENT PointerEvent)
{
	DbgPrint(
		"Multitouch Adding Pointer Event  PID: %d  BID: %d  FLAGS: %02x  X: %d  Y: %d",
		PointerEvent->PointerId,
		PointerEvent->ButtonId,
		PointerEvent->Flags,
		PointerEvent->X,
		PointerEvent->Y
	);

	ExAcquireFastMutex(&MtPendingBufferLock, false);

	size_t NextHead = MtPendingWriteHead + 1;
	NextHead %= MT_PENDING_BUFFER_COUNT;
	if (NextHead == MtPendingReadHead)
	{
		DbgPrint("Zephyr: Multitouch buffer overflow!");
		ExReleaseFastMutex(&MtPendingBufferLock);
		return;
	}

	memcpy(&MtPendingBuffer[MtPendingWriteHead], PointerEvent, sizeof(IOCTL_POINTER_EVENT));
	MtPendingWriteHead = NextHead;

	ExReleaseFastMutex(&MtPendingBufferLock);
	KeReleaseSemaphore(&MtPendingReadsSemaphore, 6, MTOUCH_PRIORITY_BOOST);
}

static BSTATUS MtReadBufferedByte(uint8_t* OutByte, bool NonBlock)
{
	// NOTE: This sounds racey.  However, outside of this function, the only
	// way the state of this semaphore can go is UP.
	if (NonBlock && KeReadStateSemaphore(&MtPendingReadsSemaphore) <= 0)
	{
		return STATUS_BLOCKING_OPERATION;
	}

	BSTATUS Status;
	Status = KeWaitForSingleObject(
		&MtPendingReadsSemaphore,
		true,             // AlertableWait
		TIMEOUT_INFINITE, // TimeoutMS
		KeGetPreviousMode()
	);

	if (FAILED(Status)) {
		return Status;
	}

	ExAcquireFastMutex(&MtPendingBufferLock, false);

	if (MtPendingReadHead == MtPendingWriteHead)
	{
		// This SHOULDN'T HAPPEN!
		ExReleaseFastMutex(&MtPendingBufferLock);

		DbgPrint("Bogus read?");
		ASSERT(!"Bogus read from multitouch");

		return STATUS_HARDWARE_IO_ERROR;
	}

	uint8_t Byte;
	const uint8_t* Source = (void*) (&MtPendingBuffer[MtPendingReadHead]);
	Source += MtPendingReadOffset;
	MtPendingReadOffset++;
	Byte = *Source;

	if (MtPendingReadOffset >= sizeof(IOCTL_POINTER_EVENT))
	{
		MtPendingReadOffset = 0;
		MtPendingReadHead = (MtPendingReadHead + 1) % MT_PENDING_BUFFER_COUNT;
	}

	ExReleaseFastMutex(&MtPendingBufferLock);
	*OutByte = Byte;
	return STATUS_SUCCESS;
}

BSTATUS MtRead(
	PIO_STATUS_BLOCK Iosb,
	UNUSED PFCB Fcb,
	UNUSED uint64_t Offset,
	PMDL Mdl,
	uint32_t Flags
)
{
	void* Buffer = NULL;
	BSTATUS Status;
	Status = MmMapPinnedPagesMdl(Mdl, &Buffer);
	if (FAILED(Status))
	{
		Iosb->Status = Status;
		return Status;
	}

	// N.B. no need to unmap the pinned pages, they'll be unmapped automatically
	// by the I/O manager.

	size_t Length = Mdl->ByteCount;

	uint8_t* BufferBytes = Buffer;

	for (size_t i = 0; i < Length; i++)
	{
		bool NonBlock = (Flags & IO_RW_NONBLOCK) || ((Flags & IO_RW_NONBLOCK_UNLESS_EMPTY) && i != 0);

		Status = MtReadBufferedByte(
			&BufferBytes[i],
			NonBlock
		);

		if (FAILED(Status))
		{
			Iosb->BytesRead = i;
			Iosb->Status = Status;
			return Status;
		}
	}

	Iosb->BytesRead = Length;
	Iosb->Status = STATUS_SUCCESS;
	return STATUS_SUCCESS;
}

bool MtSeekable(UNUSED PFCB Fcb)
{
	return false;
}

IO_DISPATCH_TABLE MtDispatchTable = {
	.Read = &MtRead,
	.Seekable = &MtSeekable,
	.Flags = DISPATCH_FLAG_EXCLUSIVE,
};

BSTATUS MtCreateDeviceObject()
{
	BSTATUS Status;

	ExInitializeFastMutex(&MtPendingBufferLock);

	KeInitializeSemaphore(
		&MtPendingReadsSemaphore,
		0       // PermitCount
	);

	Status = IoCreateDevice(
		MtDriverObject,
		0,                      // DeviceExtensionSize
		sizeof (FCB_EXTENSION), // FcbExtensionSize
		"ZephyrMultitouch",
		DEVICE_TYPE_CHARACTER,
		false,
		&MtDispatchTable,
		&MtDeviceObject
	);

	if (FAILED(Status))
	{
		DbgPrint("IoCreateDevice for Zephyr Multitouch failed: %d", Status);
		return Status;
	}

	MtFcbExtension = Extension(MtDeviceObject->Fcb);

	return Status;
}
