/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ha/i2c.c

Abstract:
	This module contains the implementation of the I2C
	driver for the S5L8900 platform.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 26 December 2026
***/
#include "hali.h"
#include <mm.h>
#include <string.h>
#include "gpio.h"
#include "i2c.h"
#include "clock.h"
#include "chipid.h"

#ifdef CONFIG_SMP
#error TODO: synchronize with KeSynchronizeInterrupt instead of disabling interrupts!
#endif

// TODO: Seems like this COULD do interrupt-driven I/O but OpeniBoot doesn't.

static const uintptr_t HalI2CAddresses[I2C_PORT_COUNT] = {
	I2C0_BASE,
	I2C1_BASE
};

static const uint16_t HalI2CSclPins[I2C_PORT_COUNT] = {
	I2C0_SCL_GPIO,
	I2C1_SCL_GPIO
};

static const uint16_t HalI2CSdaPins[I2C_PORT_COUNT] = {
	I2C0_SDA_GPIO,
	I2C1_SDA_GPIO
};

static const uint8_t HalI2CClockGates[I2C_PORT_COUNT] = {
	I2C0_CLOCK_GATE,
	I2C1_CLOCK_GATE
};

static I2C_PORT HalI2cPorts[I2C_PORT_COUNT];

static void HalI2cShortDelay()
{
	uint64_t Until = HalGetTickCount() + 500;
	while (HalGetTickCount() < Until) ASM("":::"memory");
}

void HalInitI2cPort(PI2C_PORT Port)
{
	Port->Frequency = (uint32_t)(256000000000ULL / HalGetClockFrequency(FREQ_BASE_PERIPHERAL));

	int DivisorRequired = 640000 / Port->Frequency;
	int Prescaler;

	if (DivisorRequired < 512) {
		// round up
		Port->I2CCtrlSettings = I2C_CTRL_INIT | I2C_CTRL_TXCLKSRC_FPCLK16;
		Prescaler = ((DivisorRequired + 0x1F) >> 5) - 1;
	}
	else {
		Port->I2CCtrlSettings = I2C_CTRL_INIT | I2C_CTRL_TXCLKSRC_FPCLK512;
		Prescaler = ((DivisorRequired + 0x1FF) >> 9) - 1;
	}

	if (Prescaler == 0) {
		Prescaler = 1;
	}

	Port->I2CCtrlSettings |= Prescaler;

	HalFselGpio(Port->SdaGpio, 0xE);

	for (int i = 0; i < 19; i++) {
		HalFselGpio(Port->SclGpio, ((i % 2) == 1) ? 0xE : 0x0);
		HalI2cShortDelay();
	}

	HalFselGpio(Port->SclGpio, 0x2);
	HalFselGpio(Port->SdaGpio, 0x2);
}

void HalRunI2C(PI2C_PORT Port)
{
	bool Retry = false;
	while (Port->OperationResult == 0 || Retry)
	{
		Retry = false;

		switch (Port->State)
		{
			case I2C_STATE_START:
			{
				if (Port->RegisterCount != 0)
				{
					REG(Port->BaseAddress, I2C_CTRL) = Port->I2CCtrlSettings;
					REG(Port->BaseAddress, I2C_DS)   = Port->I2cAddress & ~1;
					Port->OperationResult = OPERATION_SEND;

					uint32_t I2CStatCurrent = 0;
					I2CStatCurrent |= I2C_STATUS_MODE_MASTERTX << I2C_STATUS_MODE_SHIFT;
					I2CStatCurrent |= I2C_STATUS_STARTSTOPGEN_START << I2C_STATUS_STARTSTOPGEN_SHIFT;
					I2CStatCurrent |= 1 << I2C_STATUS_DATAOUTPUT_ENABLE_SHIFT;

					Port->I2CStatCurrent = I2CStatCurrent;
					REG(Port->BaseAddress, I2C_STATUS) = I2CStatCurrent;

					Port->Cursor = 0;
					Port->State = I2C_STATE_SEND_REGS;
				}
				else
				{
					Port->OperationResult = 0;
					Port->State = I2C_STATE_SETUP;
					Retry = true;
				}
				break;
			}
			case I2C_STATE_SEND_REGS:
			{
				if (REG(Port->BaseAddress, I2C_STATUS) & I2C_STATUS_LASTRECEIVEDBIT)
				{
					LogMsg("I2C: Didn't receive ack before reg/cmd %d.", Port->Cursor);
					Port->ErrorCode = STATUS_HARDWARE_IO_ERROR;
					Port->State = I2C_STATE_FINISH;
					Retry = true;
					break;
				}

				if (Port->Cursor != Port->RegisterCount)
				{
					Port->OperationResult = OPERATION_SEND;
					REG(Port->BaseAddress, I2C_DS)   = Port->Registers[Port->Cursor++];
					REG(Port->BaseAddress, I2C_CTRL) = Port->I2CCtrlSettings | I2C_CTRL_INTPENDING;
				}
				else
				{
					Port->State = I2C_STATE_DONE_REGS;
					Retry = true;
				}

				break;
			}
			case I2C_STATE_DONE_REGS:
			{
				if (Port->IsWrite)
				{
					Port->State = I2C_STATE_SETUP;
					Retry = true;
					break;
				}

				Port->OperationResult = OPERATION_CONDITIONCHANGE;

				uint32_t I2CStatCurrent = 0;
				I2CStatCurrent |= I2C_STATUS_MODE_MASTERRX << I2C_STATUS_MODE_SHIFT;
				I2CStatCurrent |= I2C_STATUS_STARTSTOPGEN_MASK << I2C_STATUS_STARTSTOPGEN_SHIFT;

				Port->I2CStatCurrent = I2CStatCurrent;
				REG(Port->BaseAddress, I2C_STATUS) = I2CStatCurrent;
				REG(Port->BaseAddress, I2C_CTRL)   = Port->I2CCtrlSettings | I2C_CTRL_INTPENDING;

				Port->State = I2C_STATE_SETUP;
				Retry = true;
				break;
			}
			case I2C_STATE_SETUP:
			{
				REG(Port->BaseAddress, I2C_CTRL) = Port->I2CCtrlSettings | I2C_CTRL_ACKGEN;
				Port->OperationResult = OPERATION_SEND;

				uint32_t I2CStatCurrent = 0;
				if (Port->IsWrite)
				{
					REG(Port->BaseAddress, I2C_DS)   = Port->I2cAddress & ~1;
					I2CStatCurrent |= I2C_STATUS_MODE_MASTERTX << I2C_STATUS_MODE_SHIFT;
					I2CStatCurrent |= I2C_STATUS_STARTSTOPGEN_START << I2C_STATUS_STARTSTOPGEN_SHIFT;
					I2CStatCurrent |= 1 << I2C_STATUS_DATAOUTPUT_ENABLE_SHIFT;
				}
				else
				{
					REG(Port->BaseAddress, I2C_DS)   = Port->I2cAddress | 1;
					I2CStatCurrent |= I2C_STATUS_MODE_MASTERRX << I2C_STATUS_MODE_SHIFT;
					I2CStatCurrent |= I2C_STATUS_STARTSTOPGEN_START << I2C_STATUS_STARTSTOPGEN_SHIFT;
					I2CStatCurrent |= 1 << I2C_STATUS_DATAOUTPUT_ENABLE_SHIFT;
				}

				Port->I2CStatCurrent = I2CStatCurrent;
				REG(Port->BaseAddress, I2C_STATUS) = I2CStatCurrent;

				Port->Cursor = 0;
				if (Port->IsWrite) {
					Port->State = I2C_STATE_TX;
				}
				else {
					Port->State = I2C_STATE_RX_SETUP;
				}
				break;
			}
			case I2C_STATE_TX:
			{
				if (REG(Port->BaseAddress, I2C_STATUS) & I2C_STATUS_LASTRECEIVEDBIT)
				{
					LogMsg("I2C: Didn't receive ack before byte %d.", Port->Cursor);
					Port->ErrorCode = STATUS_HARDWARE_IO_ERROR;
					Port->State = I2C_STATE_FINISH;
					Retry = true;
					break;
				}

				if (Port->Cursor != Port->BufferLength)
				{
					Port->OperationResult = OPERATION_SEND;
					REG(Port->BaseAddress, I2C_DS) = Port->Buffer[Port->Cursor++];
					REG(Port->BaseAddress, I2C_CTRL) =
						Port->I2CCtrlSettings | I2C_CTRL_INTPENDING | I2C_CTRL_ACKGEN;
				}
				else
				{
					Port->State = I2C_STATE_FINISH;
					Retry = true;
				}
				break;
			}
			case I2C_STATE_RX:
			{
				Port->Buffer[Port->Cursor++] = REG(Port->BaseAddress, I2C_DS);

				__attribute__((fallthrough));
			}
			case I2C_STATE_RX_SETUP:
			{
				if (Port->Cursor == 0 && (REG(Port->BaseAddress, I2C_STATUS) & I2C_STATUS_LASTRECEIVEDBIT) != 0)
				{
					LogMsg("I2C: Didn't receive ack before byte %d for rx.", Port->Cursor);
					Port->ErrorCode = STATUS_HARDWARE_IO_ERROR;
					Port->State = I2C_STATE_FINISH;
					Retry = true;
					break;
				}

				if (Port->Cursor == Port->BufferLength)
				{
					Port->State = I2C_STATE_FINISH;
					break;
				}

				if (Port->Cursor == Port->BufferLength - 1) {
					// Last Byte
					Port->I2CCtrlSettings &= ~I2C_CTRL_ACKGEN;
				}

				Port->OperationResult = OPERATION_SEND;
				Port->State = I2C_STATE_RX;
				REG(Port->BaseAddress, I2C_CTRL) = Port->I2CCtrlSettings | I2C_CTRL_INTPENDING;
				break;
			}
			case I2C_STATE_FINISH:
			{
				Port->OperationResult = OPERATION_CONDITIONCHANGE;
				Port->I2CStatCurrent &= ~(I2C_STATUS_STARTSTOPGEN_MASK << I2C_STATUS_STARTSTOPGEN_SHIFT);

				if (Port->IsWrite) {
					Port->I2CStatCurrent &= ~(I2C_STATUS_MODE_SLAVETX << I2C_STATUS_MODE_SHIFT);
				}

				REG(Port->BaseAddress, I2C_STATUS) = Port->I2CStatCurrent;
				REG(Port->BaseAddress, I2C_CTRL)   = Port->I2CCtrlSettings | I2C_CTRL_INTPENDING;
				Port->State = I2C_STATE_IDLE;
				break;
			}
			case I2C_STATE_IDLE:
			{
				DbgPrint("I2C: This state shouldn't be reached.");
				break;
			}
		}
	}
}

BSTATUS HalI2cReadWrite(PI2C_PORT Port)
{
	REG(Port->BaseAddress, I2C_CTRL) = Port->I2CCtrlSettings;

	Port->I2CCtrlSettings |= I2C_CTRL_ACKGEN;
	Port->State = I2C_STATE_START;
	Port->ErrorCode = STATUS_SUCCESS;
	Port->OperationResult = 0;

	REG(Port->BaseAddress, I2C_REG20) = I2C_CTRL_INIT;

	HalRunI2C(Port);

	if (FAILED(Port->ErrorCode)) {
		return Port->ErrorCode;
	}

	while (true)
	{
		uint32_t HardwareStatus;
		do
		{
			HardwareStatus = REG(Port->BaseAddress, I2C_REG20);
			REG(Port->BaseAddress, I2C_REG20) = HardwareStatus;
			Port->OperationResult &= ~HardwareStatus;
		}
		while (HardwareStatus != 0);

		if (Port->State == I2C_STATE_IDLE) {
			break;
		}

		HalRunI2C(Port);
	}

	return Port->ErrorCode;
}

BSTATUS HalI2cReceive(int Bus, int I2cAddress, const uint8_t* Registers, size_t RegisterCount, void* Buffer, size_t BufferLength)
{
	if (Bus < 0 || Bus >= I2C_PORT_COUNT || I2cAddress > 0xFF || I2cAddress < 0) {
		DbgPrint("HalI2CReceive: Invalid parameters");
		return STATUS_INVALID_PARAMETER;
	}

	PI2C_PORT Port = &HalI2cPorts[Bus];
	KIPL Ipl;
	KeAcquireSpinLock(&Port->SpinLock, &Ipl);

	Port->I2cAddress = I2cAddress;
	Port->IsWrite = false;
	Port->Registers = Registers;
	Port->RegisterCount = RegisterCount;
	Port->Buffer = Buffer;
	Port->BufferLength = BufferLength;

	BSTATUS Status = HalI2cReadWrite(Port);

	KeReleaseSpinLock(&Port->SpinLock, Ipl);
	return Status;
}

BSTATUS HalI2cSend(int Bus, int I2cAddress, const void* Buffer, int BufferLength)
{
	if (Bus < 0 || Bus >= I2C_PORT_COUNT || I2cAddress > 0xFF || I2cAddress < 0) {
		DbgPrint("HalI2CSend: Invalid parameters");
		return STATUS_INVALID_PARAMETER;
	}

	PI2C_PORT Port = &HalI2cPorts[Bus];
	KIPL Ipl;
	KeAcquireSpinLock(&Port->SpinLock, &Ipl);

	Port->I2cAddress = I2cAddress;
	Port->IsWrite = true;
	Port->Registers = NULL;
	Port->RegisterCount = 0;
	Port->Buffer = (void*) Buffer;
	Port->BufferLength = BufferLength;

	BSTATUS Status = HalI2cReadWrite(Port);

	KeReleaseSpinLock(&Port->SpinLock, Ipl);
	return Status;
}

void HalInitI2C()
{
	for (int i = 0; i < I2C_PORT_COUNT; i++)
	{
		HalSetEnabledClockGate(HalI2CClockGates[i], true);
	}

	for (int i = 0; i < I2C_PORT_COUNT; i++)
	{
		PI2C_PORT Port = &HalI2cPorts[i];
		memset(Port, 0, sizeof *Port);

		Port->BaseAddress = MmMapIoSpace(
			HalI2CAddresses[i],
			PAGE_SIZE,
			MM_PROT_READ | MM_PROT_WRITE | MM_MISC_DISABLE_CACHE,
			POOL_TAG("I2CP")
		);

		if (!Port->BaseAddress) {
			KeCrash("Hal: Cannot map I2C ports");
		}

		Port->PortNumber = i;
		Port->SclGpio = HalI2CSclPins[i];
		Port->SdaGpio = HalI2CSdaPins[i];

		HalInitI2cPort(Port);
	}
}
