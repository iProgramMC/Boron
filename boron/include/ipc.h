/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ipc.h

Abstract:
	This header file contains declarations for the Boron local
	interprocess communication (IPC) port object and its interfaces.

Author:
	iProgramInCpp - 13 June 2026
***/
#pragma once

#include <mm.h>

typedef struct tagIPC_PORT IPC_PORT, *PIPC_PORT;

struct tagIPC_PORT
{
	int Dummy;
};

#ifdef KERNEL

bool IpcInitSystem();

#endif
