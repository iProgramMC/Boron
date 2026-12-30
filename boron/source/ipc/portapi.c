/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	portapi.c

Abstract:
	This module defines the user-facing port system service APIs.

Author:
	iProgramInCpp - 28 December 2026
***/
#include <ipc.h>

// NOTE: Every buffer passed into an OUT PPORT_MESSAGE parameter should be of size
// PORT_MAX_MESSAGE_LENGTH.  Prefer using a PORT_MESSAGE_BUFFER object.
