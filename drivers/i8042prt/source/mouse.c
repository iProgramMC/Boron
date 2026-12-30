/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	mouse.c

Abstract:
	This module implements the interrupt part of the
	i8042 mouse device driver.

Author:
	iProgramInCpp - 30 December 2026
***/
#include "mouse.h"
#include <hal.h>

static KINTERRUPT MouInterrupt;
static KSPIN_LOCK MouInterruptLock;
static KDPC MouDpc;

static uint8_t  MouBufferInt[4096];
static uint8_t  MouBuffer[4096];
static uint16_t MouPendingReads;

KEVENT MouCommandFinishedEvent;

// Fetches the bytes read from the mouse controller.
static int MouFetchBuffer(UNUSED void* Context)
{
	// Fetch the amount of key codes and reset it to zero.
	int Result = MouPendingReads;
	MouPendingReads = 0;

	// Copy the buffer over.
#ifdef SECURE
	memcpy(MouBuffer, MouBufferInt, sizeof MouBufferInt);
	memset(MouBufferInt, 0, sizeof MouBufferInt);
#else
	memcpy(MouBuffer, MouBufferInt, Result);
#endif

	// Return the amount of key codes that have been received.
	return Result;
}

// N.B.  This DPC can only run on the same processor as the interrupt source.
static void MouDpcRoutine(UNUSED PKDPC Dpc, UNUSED void* Context, UNUSED void* SysArg1, UNUSED void* SysArg2)
{
	// Fetch the bytes that have been read from the keyboard controller.
	//
	// Perform this operation at the IPL of the keyboard interrupt
	// to ensure atomicity with it, and to ensure that no keyboard
	// inputs are being missed.
	int Count = KeSynchronizeExecution(&MouInterrupt, 0, MouFetchBuffer, NULL);

	for (int i = 0; i < Count; i++) {
		MouProcessByte(MouBuffer[i]);
	}

#ifdef SECURE
	memset(MouBuffer, 0, sizeof MouBuffer);
#endif
}

static void MouInterruptRoutine(UNUSED PKINTERRUPT Interrupt, void* Context)
{
	// TODO: Is this necessary?
	uint8_t Status = KePortReadByte(I8042_PORT_STATUS);
	if (~Status & I8042_STATUS_OUTPUT_FULL)
		return;

	uint8_t Data = KePortReadByte(I8042_PORT_DATA);

	if (MouPendingReads >= sizeof MouBufferInt) {
		// Data not read fast enough!
		return;
	}

	MouBufferInt[MouPendingReads] = Data;
	MouPendingReads++;

	if (MouPendingReads != 1)
		return;

	KeInitializeDpc(&MouDpc, MouDpcRoutine, Context);
	KeSetImportantDpc(&MouDpc, true);
	KeEnqueueDpc(&MouDpc, NULL, NULL);
}

void MouInitialize(int Vector, KIPL Ipl)
{
	// TODO: Maybe we should reform the KeInitializeInterrupt to actually operate on legacy IRQs?
	// Example: IrqNum IN [0, 32) -> Legacy IRQ, IrqNum | 0x10000000 -> MSI IRQ or whatever else.
	// This would avert the need to configure the IOAPIC directly in the driver.

	KeInitializeInterrupt(
		&MouInterrupt,
		MouInterruptRoutine,
		NULL,
		&MouInterruptLock,
		Vector,
		Ipl,
		false
	);

	if (!KeConnectInterrupt(&MouInterrupt))
		KeCrash("MouInitialize: Cannot connect interrupt");

	// Clear the mouse input queue.
	while (KePortReadByte(I8042_PORT_STATUS) & I8042_STATUS_OUTPUT_FULL)
		KePortReadByte(I8042_PORT_DATA);
}
