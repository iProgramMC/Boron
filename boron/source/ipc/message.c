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
	PIPC_PORT_MESSAGE Message = MmAllocatePool(POOL_PAGED, sizeof(IPC_PORT_MESSAGE));
	if (!Message) {
		return NULL;
	}

	Message->RepliedToThread = NULL;
	Message->PortContext = NULL;
	return Message;
}

// Frees a message block.
void IpcFreeMessage(PIPC_PORT_MESSAGE Message)
{
	if (Message->RepliedToThread) {
		ObDereferenceObject(Message->RepliedToThread);
		Message->RepliedToThread = NULL;
	}

	return MmFreePool(Message);
}

// Enqueues a message onto a message queue.
// After this, the message queue object will acquire ownership of the message object.
void IpcPushMessage(
	PIPC_PORT_MESSAGE Message,
	PIPC_PORT_MESSAGE_QUEUE MessageQueue,
	PETHREAD CurrentThread
)
{
	ExAcquireFastMutex(&MessageQueue->Mutex, false);

	Message->Header.MessageId = ++MessageQueue->NextMessageId;
	InsertTailList(&MessageQueue->MessageList, &Message->Entry);

	CurrentThread->IpcReplyMessage = Message;

	ExReleaseFastMutex(&MessageQueue->Mutex);
	KeReleaseSemaphore(&MessageQueue->Semaphore, 1, IPC_BOOST_LEVEL);
}

BSTATUS IpcPopMessage(
	PIPC_PORT_MESSAGE_QUEUE MessageQueue,
	PIPC_PORT_MESSAGE* OutMessage,
	bool Alertable,
	int TimeoutMS
)
{
	BSTATUS Status;
	while (true)
	{
		// TODO: do we wait in MODE_KERNEL or KeGetPreviousMode()?
		Status = KeWaitForSingleObject(&MessageQueue->Semaphore, Alertable, TimeoutMS, MODE_KERNEL);

		if (FAILED(Status)) {
			DbgPrint("IpcPopMessage: Failed to pop message: %s", RtlGetStatusString(Status));
			return Status;
		}

		// Check if there are any new messages.  It's possible somebody else got them first.
		// TODO: Adjust the timeout value when restarting the wait.
		ExAcquireFastMutex(&MessageQueue->Mutex, false);

		if (IsListEmpty(&MessageQueue->MessageList)) {
			ExReleaseFastMutex(&MessageQueue->Mutex);
			continue;
		}

		break;
	}

	PLIST_ENTRY ListEntry = MessageQueue->MessageList.Flink;
	RemoveEntryList(ListEntry);

	PIPC_PORT_MESSAGE Message = CONTAINING_RECORD(ListEntry, IPC_PORT_MESSAGE, Entry);
	*OutMessage = Message;
	return STATUS_SUCCESS;
}

// NOTE: Nothing to do with the I/O message queue.  Maybe I should rename that one.
void IpcInitializeMessageQueue(PIPC_PORT_MESSAGE_QUEUE MessageQueue)
{
	ExInitializeFastMutex(&MessageQueue->Mutex);
	KeInitializeSemaphore(&MessageQueue->Semaphore, 0);
	InitializeListHead(&MessageQueue->MessageList);

	MessageQueue->NextMessageId = 0;
}
