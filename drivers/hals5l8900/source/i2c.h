/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ha/i2c.h

Abstract:
	This header defines I2C-related definitions.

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
#pragma once

// Base Addresses
#define I2C0_BASE 0x3C600000
#define I2C1_BASE 0x3C900000

#define I2C_CTRL   0x00
#define I2C_STATUS 0x04
#define I2C_ADDR   0x08
#define I2C_DS     0x0C
#define I2C_LC     0x10
#define I2C_REG14  0x14
#define I2C_REG18  0x18
#define I2C_REG1C  0x1C
#define I2C_REG20  0x20

#define I2C_CTRL_INIT              0x3F00
#define I2C_CTRL_ACKGEN            (1 << 7)
#define I2C_CTRL_TXCLKSRC_FPCLK16  (0 << 6)
#define I2C_CTRL_TXCLKSRC_FPCLK512 (1 << 6)
#define I2C_CTRL_INTENABLE         (1 << 5)
#define I2C_CTRL_INTPENDING        (1 << 4)
#define I2C_CTRL_TXCLKPRESCALEMASK  0xF

#define I2C_STATUS_MODE_SLAVERX            0
#define I2C_STATUS_MODE_SLAVETX            1
#define I2C_STATUS_MODE_MASTERRX           2
#define I2C_STATUS_MODE_MASTERTX           3
#define I2C_STATUS_MODE_SHIFT              6
#define I2C_STATUS_MODE_MASK               3
#define I2C_STATUS_STARTSTOPGEN_START      1
#define I2C_STATUS_STARTSTOPGEN_STOP       0
#define I2C_STATUS_STARTSTOPGEN_MASK       1
#define I2C_STATUS_STARTSTOPGEN_SHIFT      5
#define I2C_STATUS_DATAOUTPUT_ENABLE_SHIFT 4
#define I2C_STATUS_LASTRECEIVEDBIT         (1 << 0)

#define I2C0_SCL_GPIO 0xB02
#define I2C0_SDA_GPIO 0xB03
#define I2C1_SCL_GPIO 0x801
#define I2C1_SDA_GPIO 0x802

#define I2C0_CLOCK_GATE 0x24
#define I2C1_CLOCK_GATE 0x26

#define TX_FREQUENCY 25000

#define OPERATION_SEND (1 << 8)
#define OPERATION_CONDITIONCHANGE (1 << 13)

#define I2C_PORT_COUNT 2

enum {
	I2C_STATE_IDLE,
	I2C_STATE_START,
	I2C_STATE_SEND_REGS,
	I2C_STATE_DONE_REGS,
	I2C_STATE_SETUP,
	I2C_STATE_TX,
	I2C_STATE_RX,
	I2C_STATE_RX_SETUP,
	I2C_STATE_FINISH
};

typedef struct
{
	uint8_t* BaseAddress;

	uint16_t SclGpio;
	uint16_t SdaGpio;

	uint32_t Frequency;
	uint32_t I2CCtrlSettings;
	uint32_t I2CStatCurrent;

	// Read/write parameters
	uint8_t I2cAddress;
	char PortNumber;
	bool IsWrite;
	uint8_t State;

	BSTATUS ErrorCode;
	uint32_t OperationResult;

	const uint8_t* Registers;
	size_t RegisterCount;
	uint8_t* Buffer;
	size_t BufferLength;
	size_t Cursor;

	KSPIN_LOCK SpinLock;
}
I2C_PORT, *PI2C_PORT;

void HalInitI2C();

BSTATUS HalI2cReceive(int Bus, int I2cAddress, const uint8_t* Registers, size_t RegisterCount, void* Buffer, size_t BufferLength);

BSTATUS HalI2cSend(int Bus, int I2cAddress, const void* Buffer, int BufferLength);
