/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptclose.c

Abstract:
	This module implements the local IPC port object's close
	and delete routines.

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"

void IpcDestroyPortQueue(PIPC_PORT_OBJECT Port)
{
	PIPC_PORT_OBJECT ConnectionPort = NULL;

	ExAcquireFastMutex(&IpcLock, false);

	if (Port->Type != PORT_UNCONNECTED_COMMUNICATION && Port->ConnectedPort)
	{
		// Disconnect us from the connected port.
		ASSERT(Port->ConnectedPort->ConnectedPort == Port);
		Port->ConnectedPort->ConnectedPort = NULL;

		ConnectionPort = Port->ConnectedPort->ConnectionPort;
		if (ConnectionPort) {
			Port->ConnectedPort->ConnectionPort = NULL;
		}
	}

	if (Port->Type == PORT_SERVER_CONNECTION)
	{
		Port->Flags |= PORT_FLAGS_NAMELESS;
	}

	// Walk all threads on the reply chain head and reply to them with a disconnection message.
	PLIST_ENTRY ListEntry = Port->ReplyChainHead.Flink;
	while (ListEntry != &Port->ReplyChainHead)
	{
		PETHREAD Thread = CONTAINING_RECORD(ListEntry, ETHREAD, IpcReplyChainEntry);

		// Move on to the next entry before this one's removed
		ListEntry = ListEntry->Flink;

		RemoveEntryList(&Thread->IpcReplyChainEntry);
		InitializeListHead(&Thread->IpcReplyChainEntry);

		// If somebody is waiting, release them.
		if (!KeReadStateSemaphore(&Thread->IpcReplySemaphore))
		{
			// TODO: get the message pointer from the thread, and see if they've got
			// a section or something we need to dereference.

			Thread->IpcReplyMessageId = 0;
			KeReleaseSemaphore(&Thread->IpcReplySemaphore, 1, IPC_BOOST_LEVEL);
		}
	}

	// Loop through enqueued messages and free them.
	ListEntry = Port->MessageQueue.MessageList.Flink;
	while (ListEntry != &Port->MessageQueue.MessageList)
	{
		PIPC_PORT_MESSAGE Message = CONTAINING_RECORD(ListEntry, IPC_PORT_MESSAGE, Entry);
		ListEntry = ListEntry->Flink;

		RemoveEntryList(&Message->Entry);
		InitializeListHead(&Message->Entry);

		IpcFreeMessage(Message);
	}

	ExReleaseFastMutex(&IpcLock);

	if (ConnectionPort) {
		ObDereferenceObject(ConnectionPort);
	}
}

void IpcDeletePortObject(void* PortObjectV)
{
	PIPC_PORT_OBJECT Port = PortObjectV;

	if (Port->Type == PORT_SERVER_COMMUNICATION)
	{
		// Dereference the client thread.
		ExAcquireFastMutex(&IpcLock, false);

		PETHREAD ClientThread = Port->ClientThread;
		Port->ClientThread = NULL;

		ExReleaseFastMutex(&IpcLock);

		if (ClientThread) {
			ObDereferenceObject(Port->ClientThread);
		}
	}

	if (Port->Type == PORT_CLIENT_COMMUNICATION)
	{
		// TODO: send a message to the server that we're done.
	}

	IpcDestroyPortQueue(Port);

	if (Port->SectionsMappedInProcess && (Port->ClientSectionBase || Port->ServerSectionBase))
	{
		// TODO: don't do such low-level access to Mm
		BSTATUS Status;
		PEPROCESS ProcessRestore = PsSetAttachedProcess(Port->SectionsMappedInProcess);

		Status = MmDecommitVirtualMemory(
			(uintptr_t) Port->ClientSectionBase,
			Port->ClientSectionSize
		);

		if (FAILED(Status)) {
			DbgPrint("Ipc: non-fatal error: cannot decommit client section base: %s", RtlGetStatusString(Status));
		}

		Status = MmDecommitVirtualMemory(
			(uintptr_t) Port->ServerSectionBase,
			Port->ServerSectionSize
		);

		if (FAILED(Status)) {
			DbgPrint("Ipc: non-fatal error: cannot decommit server section base: %s", RtlGetStatusString(Status));
		}

		PsSetAttachedProcess(ProcessRestore);

		Port->ClientSectionBase = NULL;
		Port->ServerSectionBase = NULL;

		ObDereferenceObject(Port->SectionsMappedInProcess);
		Port->SectionsMappedInProcess = NULL;
	}

	// Dereference the connection port, if needed.
	PIPC_PORT_OBJECT ConnectionPort = Port->ConnectionPort;
	if (ConnectionPort)
	{
		ExAcquireFastMutex(&IpcLock, false);

		PLIST_ENTRY ListEntry = ConnectionPort->DataInfoChainHead.Flink;
		while (ListEntry != &ConnectionPort->DataInfoChainHead)
		{
			PIPC_PORT_MESSAGE Message = CONTAINING_RECORD(ListEntry, IPC_PORT_MESSAGE, Entry);
			ListEntry = ListEntry->Flink;

			if (Message->Header.ClientId.ProcessId == PsGetCurrentProcess()->ProcessId)
			{
				RemoveEntryList(&Message->Entry);
				IpcFreeMessage(Message);
			}
		}

		ExReleaseFastMutex(&IpcLock);

		if (ConnectionPort != Port)
			ObDereferenceObject(ConnectionPort);

		Port->ConnectionPort = NULL;
	}

	DbgPrint("Ipc: Port %p deleted", Port);
}

void IpcClosePortObject(void* PortObjectV, int HandleCount)
{
	PIPC_PORT_OBJECT Port = PortObjectV;

	// Only server-side connection ports require this form of cleanup.
	// The rest need it only when the port loses its last reference.
	if (Port->Type == PORT_SERVER_CONNECTION && HandleCount <= 1)
	{
		IpcDestroyPortQueue(Port);
	}
}

void IpcOnThreadExited(PETHREAD Thread)
{
	ASSERT(Thread == PsGetCurrentThread());

	ExAcquireFastMutex(&IpcLock, false);

	// Remove ourselves from the IPC chain.
	if (!IsListEmpty(&Thread->IpcReplyChainEntry))
	{
		RemoveEntryList(&Thread->IpcReplyChainEntry);
		InitializeListHead(&Thread->IpcReplyChainEntry);
	}

	Thread->IpcOnThreadExitedCalled = true;
	Thread->IpcReplyMessageId = 0;

	PIPC_PORT_MESSAGE Message = Thread->IpcReplyMessage;
	Thread->IpcReplyMessage = NULL;

	if (Message) {
		IpcFreeMessage(Message);
	}

	ExReleaseFastMutex(&IpcLock);
}
