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

static void IpcDestroyPortQueue(PIPC_PORT Port)
{
	ExAcquireFastMutex(&IpcLock, false);

	if (Port->Type != PORT_TYPE_UNCONNECTED_COMMUNICATION &&
		Port->ConnectedPort)
	{
		ASSERT(Port->ConnectedPort->ConnectedPort == Port);
		Port->ConnectedPort->ConnectedPort = NULL;
	}

	PLIST_ENTRY ListEntry = Port->ReplyChainHead.Flink;
	while (ListEntry != &Port->ReplyChainHead)
	{
		PETHREAD WaitingThread = CONTAINING_RECORD(ListEntry, ETHREAD, ReplyChainEntry);
		ListEntry = ListEntry->Flink;

		RemoveEntryList(&WaitingThread->ReplyChainEntry);
		InitializeListHead(&WaitingThread->ReplyChainEntry);

		if (!KeReadStateSemaphore(&WaitingThread->ReplySemaphore))
			KeReleaseSemaphore(&WaitingThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
	}

	InitializeListHead(&Port->ReplyChainHead);

	//
	// Free each message in the queue.
	//
	// IpcFreeMessage requires us not owning the IpcLock (NOT because fast
	// mutexes aren't recursive, but because of potential deadlocks)...
	//
	// ...which is why we always free the first one. In case there's somebody
	// trying to sneak in new messages into the queue.  (This can only happen
	// for server connection ports with one or no handles)
	//
	while (!IsListEmpty(&Port->MessageQueue.ReceiveHead))
	{
		PIPC_MESSAGE_ITEM Message = CONTAINING_RECORD(
			RemoveHeadList(&Port->MessageQueue.ReceiveHead),
			IPC_MESSAGE_ITEM,
			Entry
		);
		InitializeListHead(&Message->Entry);

		ExReleaseFastMutex(&IpcLock);
		IpcFreeMessage(Message);
		ExAcquireFastMutex(&IpcLock, false);
	}

	InitializeListHead(&Port->MessageQueue.ReceiveHead);

	ExReleaseFastMutex(&IpcLock);
}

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
	PETHREAD ThreadToDeref = NULL;
	PEPROCESS ProcessToDeref = NULL;

	ExAcquireFastMutex(&IpcLock, false);

	if (Port->ClientThread) {
		ThreadToDeref = Port->ClientThread;
		Port->ClientThread = NULL;
	}

	if (Port->ServerProcess) {
		ProcessToDeref = Port->ServerProcess;
		Port->ServerProcess = NULL;
	}

	ExReleaseFastMutex(&IpcLock);

	if (Port->Type == PORT_TYPE_CLIENT_COMMUNICATION)
	{
		// Try sending a message to the server letting them know... "we closed buddy"
		PORT_MESSAGE Message;
		Message.Type = IPC_MSG_PORT_CLOSED;
		Message.ClientId = Port->CreatorId;
		Message.HeaderLength = sizeof(PORT_MESSAGE);
		Message.DataLength = 0;

		IpcRequestPort(
			Port,
			&Message
		);
	}

	IpcDestroyPortQueue(Port);

	PIPC_PORT ConnectionPort = Port->ConnectionPort;
	Port->ConnectionPort = NULL;

	if (ConnectionPort != Port) {
		ObDereferenceObject(ConnectionPort);
	}

	Port->PortContext = 0;
	Port->Type = 0;
	Port->Flags = 0;

	if (ThreadToDeref) {
		ObDereferenceObject(ThreadToDeref);
	}

	if (ProcessToDeref) {
		ObDereferenceObject(ProcessToDeref);
	}
}

void IpcClosePort(void* ObjectV, int HandleCount)
{
	PIPC_PORT Port = ObjectV;

	if (Port->Type != PORT_TYPE_SERVER_CONNECTION) {
		return;
	}

	if (HandleCount <= 1) {
		IpcDestroyPortQueue(Port);
	}
}
