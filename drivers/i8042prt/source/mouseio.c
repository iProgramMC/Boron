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

// NOTE: Called within a DPC context, so no races are possible.
void MouProcessByte(uint8_t Data)
{
	DbgPrint("I8042prt: Received byte: %02x   (active command: %02x)", Data, MouPendingCommand);

	switch (MouPendingCommand)
	{
		case 0:
		{
			// data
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

bool MouSeekable(UNUSED PFCB Fcb)
{
	return false;
}

IO_DISPATCH_TABLE MouDispatchTable = {
	//.Read = &MouRead,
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
