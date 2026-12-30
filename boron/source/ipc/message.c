/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	message.c

Abstract:
	TBA

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"

PIPC_MESSAGE_ITEM IpcAllocateMessage()
{
	PIPC_MESSAGE_ITEM Message = MmAllocatePool(POOL_PAGED, sizeof(IPC_MESSAGE_ITEM));
	if (!Message) {
		return NULL;
	}

	InitializeListHead(&Message->Entry);

	Message->PortContext = NULL;
	Message->ReplyToThread = NULL;
	Message->SenderPort = NULL;

	// TBD

	return Message;
}

void IpcFreeMessage(PIPC_MESSAGE_ITEM Message)
{
	// TBD
	PETHREAD ThreadToDeref = NULL;
	PIPC_PORT PortToDeref = NULL;
	PIPC_PORT PortToDeref2 = NULL;

	ExAcquireFastMutex(&IpcLock, false);

	if (Message->ReplyToThread) {
		ThreadToDeref = Message->ReplyToThread;
		Message->ReplyToThread = NULL;
	}

	if (Message->SenderPort) {
		PortToDeref = Message->SenderPort;
		Message->SenderPort = NULL;
	}

	if (Message->Header.Type == IPC_MSG_CONNECTION_REQUEST)
	{
		PIPC_CONNECTION_MESSAGE ConnMessage = (void*) Message->Data;
		if (ConnMessage->ClientPort)
		{
			PortToDeref2 = ConnMessage->ClientPort;
			ConnMessage->ClientPort = NULL;
		}
	}

	ExReleaseFastMutex(&IpcLock);

	if (ThreadToDeref)
		ObDereferenceObject(ThreadToDeref);
	if (PortToDeref)
		ObDereferenceObject(PortToDeref);
	if (PortToDeref2)
		ObDereferenceObject(PortToDeref2);

	MmFreePool(Message);
}

void IpcInitializeMessageQueue(PIPC_MESSAGE_QUEUE MessageQueue)
{
	KeInitializeSemaphore(&MessageQueue->Semaphore, 0);
	InitializeListHead(&MessageQueue->ReceiveHead);
}
