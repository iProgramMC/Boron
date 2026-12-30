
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

extern IO_DISPATCH_TABLE MouDispatchTable;

extern BSTATUS MouCreateDeviceObject();

void MouInitializePart2();
