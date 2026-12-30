/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	mouseio.c

Abstract:
	This module implements the I/O part of the
	i8042 mouse device driver.

Author:
	iProgramInCpp - 30 December 2026
***/
#include "mouse.h"
#include <hal.h>

#define MOUSE_PRIORITY_BOOST 12

#define MOUSE_POINTER_ID 0

typedef struct FCB_EXTENSION
{
	int Dummy;
}
FCB_EXTENSION, *PFCB_EXTENSION;

#define Extension(Fcb) ((PFCB_EXTENSION) Fcb->Extension)

uint8_t MouPendingCommand;
uint8_t MouCommandResult;
static uint8_t MouCommandStep;
extern KEVENT MouCommandFinishedEvent;

static PDEVICE_OBJECT MouDeviceObject;
static PFCB_EXTENSION MouFcbExtension;

static uint8_t MouDeviceId;
static uint8_t MouPendingData[4];
static uint8_t MouPendingDataCount;
static uint8_t MouPacketSize = 3;

#define MOU_PENDING_BUFFER_COUNT (256)

static IOCTL_POINTER_EVENT MouPendingBuffer[MOU_PENDING_BUFFER_COUNT];
static uint16_t MouPendingReadHead;
static uint16_t MouPendingWriteHead;
static uint8_t MouPendingReadOffset;
static KSEMAPHORE MouPendingReadsSemaphore;
static KSPIN_LOCK MouPendingBufferLock;

static void MouseWriteByte(uint8_t Byte)
{
	SendByte(I8042_PORT_CMD, I8042_CMD_SWITCH_PORT_2);
	SendByte(I8042_PORT_DATA, Byte);
}

static void MouEndCurrentCommand(uint8_t Data)
{
	DbgPrint("I8042prt: End of command %02x", MouPendingCommand);
	MouCommandResult = Data;
	MouPendingCommand = 0;
	KeSetEvent(&MouCommandFinishedEvent, MOUSE_PRIORITY_BOOST);
}

static_assert(sizeof(MouPendingBuffer) % sizeof(IOCTL_POINTER_EVENT) == 0, "The below code will break otherwise!");

void MouAddPointerEvent(PIOCTL_POINTER_EVENT PointerEvent)
{
	/*DbgPrint(
		"Mouse Adding Pointer Event  PID: %d  BID: %d  FLAGS: %02x  X: %d  Y: %d",
		PointerEvent->PointerId,
		PointerEvent->ButtonId,
		PointerEvent->Flags,
		PointerEvent->X,
		PointerEvent->Y
	);*/

	KIPL Ipl;
	KeAcquireSpinLock(&MouPendingBufferLock, &Ipl);

	size_t NextHead = MouPendingWriteHead + 1;
	NextHead %= MOU_PENDING_BUFFER_COUNT;
	if (NextHead == MouPendingReadHead)
	{
		DbgPrint("I8042prt: Mouse buffer overflow!");
		KeReleaseSpinLock(&MouPendingBufferLock, Ipl);
		return;
	}

	memcpy(&MouPendingBuffer[MouPendingWriteHead], PointerEvent, sizeof(IOCTL_POINTER_EVENT));
	MouPendingWriteHead = NextHead;

	KeReleaseSpinLock(&MouPendingBufferLock, Ipl);
	KeReleaseSemaphore(&MouPendingReadsSemaphore, 6, MOUSE_PRIORITY_BOOST);
}

static uint8_t MouLastFlags;

void MouFinalizeDataPacket()
{
	const int PointerEventMaxCount = 3;
	IOCTL_POINTER_EVENT PointerEvents[PointerEventMaxCount];
	int PointerEventCount = 0;

	uint8_t Flags = MouPendingData[0];
	int16_t XMovement = MouPendingData[1];
	int16_t YMovement = MouPendingData[2];

	uint8_t LastFlags = MouLastFlags;
	MouLastFlags = Flags;

	if (Flags & MOUSE_STAT_X_SIGN) {
		XMovement |= 0xFF00;
	}
	if (Flags & MOUSE_STAT_Y_SIGN) {
		YMovement |= 0xFF00;
	}

	// for some reason, PS/2 mouse reports inputs upside down.
	YMovement = -YMovement;

	uint8_t Diff = Flags ^ LastFlags;

	// Add an event for each button.
	//
	// Note that XMovement and YMovement are "consumed", because these are individual frames that
	// we are sending.
	if (Diff & MOUSE_STAT_LEFT_BUTTON)
	{
		PIOCTL_POINTER_EVENT Event = &PointerEvents[PointerEventCount++];
		Event->PointerId = MOUSE_POINTER_ID;
		Event->ButtonId = BUTTON_ID_PRIMARY;
		Event->Flags = ((Flags & MOUSE_STAT_LEFT_BUTTON) ? 0 : POINTER_RELEASE);
		Event->X = XMovement;
		Event->Y = YMovement;
		XMovement = 0;
		YMovement = 0;
	}

	if (Diff & MOUSE_STAT_RIGHT_BUTTON)
	{
		PIOCTL_POINTER_EVENT Event = &PointerEvents[PointerEventCount++];
		Event->PointerId = MOUSE_POINTER_ID;
		Event->ButtonId = BUTTON_ID_SECONDARY;
		Event->Flags = ((Flags & MOUSE_STAT_RIGHT_BUTTON) ? 0 : POINTER_RELEASE);
		Event->X = XMovement;
		Event->Y = YMovement;
		XMovement = 0;
		YMovement = 0;
	}

	// TODO: Third button

	if (XMovement != 0 || YMovement != 0)
	{
		PIOCTL_POINTER_EVENT Event = &PointerEvents[PointerEventCount++];
		Event->PointerId = MOUSE_POINTER_ID;
		Event->ButtonId = 0;
		Event->Flags = 0;
		Event->X = XMovement;
		Event->Y = YMovement;
		XMovement = 0;
		YMovement = 0;
	}

	ASSERT(PointerEventCount <= PointerEventMaxCount && "Overflow!?");

	for (int i = 0; i < PointerEventCount; i++)
	{
		MouAddPointerEvent(&PointerEvents[i]);
	}
}

// NOTE: Called within a DPC context, so no races are possible.
void MouProcessByte(uint8_t Data)
{
	//DbgPrint("I8042prt: Received byte: %02x   (active command: %02x)", Data, MouPendingCommand);

	switch (MouPendingCommand)
	{
		case 0:
		{
			MouPendingData[MouPendingDataCount++] = Data;
			if (MouPendingDataCount >= MouPacketSize) {
				MouFinalizeDataPacket();
				MouPendingDataCount = 0;
			}
			break;
		}
		case MOUSE_CMD_RESET:
		{
			if ((MouCommandStep == 0 && Data != 0xFA) ||
				(MouCommandStep == 1 && Data != 0xAA))
			{
				DbgPrint("I8042prt: On reset, got byte 0x%02x on step 0x%d", Data, MouCommandStep);
			}

			MouCommandStep++;
			if (MouCommandStep >= 3) {
				MouEndCurrentCommand(Data);
			}
			break;
		}
		case MOUSE_CMD_GET_DEVICE_ID:
		{
			if (MouCommandStep == 0 && Data != 0xFA)
			{
				DbgPrint("I8042prt: On get device ID, got byte 0x%02x on step 0x%d", Data, MouCommandStep);
			}

			MouCommandStep++;
			if (MouCommandStep >= 2) {
				MouEndCurrentCommand(Data);
			}
			break;
		}
		default:
		{
			// 1 byte of answer by default
			MouEndCurrentCommand(Data);
		}
	}
}

static uint8_t MouSendCommand(uint8_t Command)
{
	// TODO: thread safety.  It's fine for now since we do this on init only.
	MouPendingCommand = Command;
	MouCommandStep = 0;
	MouseWriteByte(Command);

	KeWaitForSingleObject(
		&MouCommandFinishedEvent,
		false,
		TIMEOUT_INFINITE,
		MODE_KERNEL
	);

	return MouCommandResult;
}

void MouInitializePart2()
{
	DbgPrint("I8042prt: Sending reset");
	MouSendCommand(MOUSE_CMD_RESET);

	DbgPrint("I8042prt: Sending set defaults");
	MouSendCommand(MOUSE_CMD_SET_DEFAULTS);

	DbgPrint("I8042prt: Sending enable report");
	MouSendCommand(MOUSE_CMD_ENABLE_REPORT);

	DbgPrint("I8042prt: Sending get device ID");
	MouDeviceId = MouSendCommand(MOUSE_CMD_GET_DEVICE_ID);

	// TODO: If 0x03 or 0x04, enable scroll wheel mode.
	DbgPrint("I8042prt: Device ID is 0x%02x", MouDeviceId);
}

extern PDRIVER_OBJECT I8042DriverObject;

static BSTATUS MouReadBufferedByte(uint8_t* OutByte, bool NonBlock)
{
	// NOTE: This sounds racey.  However, outside of this function, the only
	// way the state of this semaphore can go is UP.
	if (NonBlock && KeReadStateSemaphore(&MouPendingReadsSemaphore) <= 0)
	{
		return STATUS_BLOCKING_OPERATION;
	}

	BSTATUS Status;
	Status = KeWaitForSingleObject(
		&MouPendingReadsSemaphore,
		true,             // AlertableWait
		TIMEOUT_INFINITE, // TimeoutMS
		KeGetPreviousMode()
	);

	if (FAILED(Status)) {
		return Status;
	}

	KIPL Ipl;
	KeAcquireSpinLock(&MouPendingBufferLock, &Ipl);

	if (MouPendingReadHead == MouPendingWriteHead)
	{
		// This SHOULDN'T HAPPEN!
		KeReleaseSpinLock(&MouPendingBufferLock, Ipl);

		DbgPrint("Bogus read?");
		ASSERT(!"Bogus read from mouse");

		return STATUS_HARDWARE_IO_ERROR;
	}

	uint8_t Byte;
	const uint8_t* Source = (void*) (&MouPendingBuffer[MouPendingReadHead]);
	Source += MouPendingReadOffset;
	MouPendingReadOffset++;
	Byte = *Source;

	if (MouPendingReadOffset >= sizeof(IOCTL_POINTER_EVENT))
	{
		MouPendingReadOffset = 0;
		MouPendingReadHead = (MouPendingReadHead + 1) % MOU_PENDING_BUFFER_COUNT;
	}

	KeReleaseSpinLock(&MouPendingBufferLock, Ipl);
	*OutByte = Byte;
	return STATUS_SUCCESS;
}

BSTATUS MouRead(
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

		Status = MouReadBufferedByte(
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

bool MouSeekable(UNUSED PFCB Fcb)
{
	return false;
}

IO_DISPATCH_TABLE MouDispatchTable = {
	.Read = &MouRead,
	.Seekable = &MouSeekable,
	.Flags = DISPATCH_FLAG_EXCLUSIVE,
};

BSTATUS MouCreateDeviceObject()
{
	BSTATUS Status;

	KeInitializeEvent(
		&MouCommandFinishedEvent,
		EVENT_SYNCHRONIZATION,
		false
	);

	KeInitializeSemaphore(
		&MouPendingReadsSemaphore,
		0       // PermitCount
	);

	Status = IoCreateDevice(
		I8042DriverObject,
		0,                      // DeviceExtensionSize
		sizeof (FCB_EXTENSION), // FcbExtensionSize
		"I8042PrtMouse",
		DEVICE_TYPE_CHARACTER,
		false,
		&MouDispatchTable,
		&MouDeviceObject
	);

	if (FAILED(Status))
	{
		DbgPrint("IoCreateDevice for I8042prt Mouse failed: %d", Status);
		return Status;
	}

	MouFcbExtension = Extension(MouDeviceObject->Fcb);

	return Status;
}
