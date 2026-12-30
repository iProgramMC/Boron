
/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	main.c

Abstract:
	This header file defines extern functions and variables
	related to the i8042 mouse driver.

Author:
	iProgramInCpp - 30 December 2026
***/
#pragma once

#include <io.h>
#include <string.h>
#include "i8042.h"

#define MOUSE_CMD_RESET         0xFF
#define MOUSE_CMD_SET_DEFAULTS  0xF6
#define MOUSE_CMD_ENABLE_REPORT 0xF4
#define MOUSE_CMD_GET_DEVICE_ID 0xF2

extern IO_DISPATCH_TABLE MouDispatchTable;

extern BSTATUS MouCreateDeviceObject();

void MouInitializePart2();

void MouProcessByte(uint8_t Data);
