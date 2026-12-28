/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	message.c

Abstract:
	This module implements message allocation data.

Author:
	iProgramInCpp - 28 December 2026
***/
#include "ipci.h"

// Allocates a message block.
PIPC_PORT_MESSAGE IpcAllocateMessage()
{
	return MmAllocatePool(POOL_PAGED, sizeof(IPC_PORT_MESSAGE));
}

// Frees a message block.
void IpcFreeMessage(PIPC_PORT_MESSAGE Message)
{
	return MmFreePool(Message);
}
