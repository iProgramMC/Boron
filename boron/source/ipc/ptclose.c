/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptclose.c

Abstract:
	TBA

Author:
	iProgramInCpp - 30 December 2026
***/
#include "ipci.h"
#include <string.h>

void IpcOnThreadExit(PETHREAD Thread)
{
	ExAcquireFastMutex(&IpcLock, false);

	if (!IsListEmpty(&Thread->ReplyChainEntry))
	{
		RemoveEntryList(&Thread->ReplyChainEntry);
		InitializeListHead(&Thread->ReplyChainEntry);
	}

	Thread->IpcOnThreadExitCalled = true;
	Thread->ReplyMessageId = 0;

	PIPC_MESSAGE_ITEM Message = Thread->ReplyMessage;
	Thread->ReplyMessage = NULL;

	ExReleaseFastMutex(&IpcLock);

	if (Message) {
		IpcFreeMessage(Message);
	}
}

void IpcDeletePort(void* ObjectV)
{
	PIPC_PORT Port = ObjectV;

	// TBA

	if (Port->ClientThread) {
		ObDereferenceObject(Port->ClientThread);
		Port->ClientThread = NULL;
	}

	if (Port->ServerProcess) {
		ObDereferenceObject(Port->ServerProcess);
		Port->ServerProcess = NULL;
	}

	Port->PortContext = 0;
	Port->Type = 0;
	Port->Flags = 0;
}

void IpcClosePort(void* ObjectV, int HandleCount)
{

}
