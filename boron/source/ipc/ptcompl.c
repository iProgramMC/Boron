/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptcompl.c

Abstract:
	TBA

Author:
	iProgramInCpp - 30 December 2026
***/
#include "ipci.h"
#include <string.h>

static PIPC_MESSAGE_ITEM IpcpRemoveConnectionMessage(
	PETHREAD ClientThread,
	uint32_t MessageId
)
{
	ExAcquireFastMutex(&IpcLock, false);

	if (!ClientThread->ReplyMessage ||
		ClientThread->ReplyMessageId != MessageId ||
		ClientThread->ReplyMessage->Header.Type != IPC_MSG_CONNECTION_REQUEST)
	{
		ExReleaseFastMutex(&IpcLock);
		return NULL;
	}

	PIPC_MESSAGE_ITEM Message = ClientThread->ReplyMessage;

	// Check if the connection port is valid and is owned by this process.
	PIPC_CONNECTION_MESSAGE ConnectRequestMsg = (void*) Message->Data;
	if (!ConnectRequestMsg->ClientPort ||
		!ConnectRequestMsg->ClientPort->ConnectionPort ||
		ConnectRequestMsg->ClientPort->ConnectionPort->ServerProcess != PsGetCurrentProcess())
	{
		ExReleaseFastMutex(&IpcLock);
		return NULL;
	}

	ClientThread->ReplyMessage = NULL;
	ClientThread->ReplyMessageId = 0;

	ExReleaseFastMutex(&IpcLock);
	return Message;
}

BSTATUS OSAcceptConnectPort(
	PHANDLE OutPortHandle,
	void* PortContext,
	PPORT_MESSAGE ConnectionRequest,
	bool AcceptConnection,
	PPORT_VIEW InOutServerView,
	PREMOTE_PORT_VIEW OutClientView
)
{
	BSTATUS Status;
	PIPC_PORT ConnectionPort;
	PIPC_PORT ServerPort;
	PIPC_PORT ClientPort;
	HANDLE Handle;
	PORT_MESSAGE CapturedConnectionRequest;
	PEPROCESS ClientProcess;
	PETHREAD ClientThread;
	PIPC_MESSAGE_ITEM Message;
	PIPC_CONNECTION_MESSAGE ConnectRequestMsg;

	if (InOutServerView || OutClientView) {
		DbgPrint("Ipc: Don't support InOutServerView/OutClientView for now.");
		return STATUS_UNIMPLEMENTED;
	}

	Status = MmSafeCopy(
		&CapturedConnectionRequest,
		ConnectionRequest,
		sizeof(CapturedConnectionRequest),
		KeGetPreviousMode(),
		false  // VerifyDest
	);

	if (FAILED(Status)) {
		return Status;
	}

	if (CapturedConnectionRequest.MessageId == 0) {
		return STATUS_INVALID_PARAMETER;
	}
	if (CapturedConnectionRequest.ClientId.ProcessId == 0) {
		return STATUS_INVALID_PARAMETER;
	}

	Status = PsLookupProcessThreadByClientId(
		&CapturedConnectionRequest.ClientId,
		&ClientProcess,
		&ClientThread
	);

	if (FAILED(Status)) {
		return Status;
	}

	Message = IpcpRemoveConnectionMessage(
		ClientThread,
		CapturedConnectionRequest.MessageId
	);

	if (!Message)
	{
		DbgPrint("Ipc: Attempted to accept a connection for a thread which doesn't have a pending connection");
		ObDereferenceObject(ClientProcess);
		ObDereferenceObject(ClientThread);
		return STATUS_REPLY_MESSAGE_MISMATCH;
	}

	ConnectRequestMsg = (void*) Message->Data;

	ClientPort = ConnectRequestMsg->ClientPort;
	ConnectionPort = ClientPort->ConnectionPort;

	Message->Header.DataLength = sizeof(IPC_CONNECTION_MESSAGE);
	Message->Header.HeaderLength = sizeof(PORT_MESSAGE);
	Message->Header.Type = IPC_MSG_REPLY;
	Message->Header.ClientId = CapturedConnectionRequest.ClientId;
	Message->Header.MessageId = CapturedConnectionRequest.MessageId;

	if (!AcceptConnection)
	{
		DbgPrint("Ipc: Refusing connection.");
		Status = STATUS_SUCCESS;
		goto Failure;
	}

	// Create a nameless port object, which will be our client port.
	Status = ObCreateObject(
		(void**) &ServerPort,
		NULL,   // ParentDirectory
		IpcPortObjectType,
		NULL,   // ObjectName
		OB_FLAG_NO_DIRECTORY,
		sizeof(IPC_PORT)
	);

	if (FAILED(Status)) {
		goto Failure;
	}

	memset(ServerPort, 0, sizeof(*ClientPort));

	ServerPort->Type = PORT_TYPE_SERVER_COMMUNICATION;
	ServerPort->PortContext = NULL;
	ServerPort->ConnectionPort = ObReferenceObjectByPointer(ConnectionPort);
	ServerPort->PortContext = PortContext;
	IpcInitializeMessageQueue(&ServerPort->MessageQueue);
	InitializeListHead(&ServerPort->ReplyChainHead);

	// Note: These references are NOT counted with the usual reference counting
	// mechanism.  This is to avoid a reference cycle and avert the need for a
	// separate system call to close a pair of ports.
	ExAcquireFastMutex(&IpcLock, false);
	ServerPort->ConnectedPort = ClientPort;
	ClientPort->ConnectedPort = ServerPort;

	ServerPort->CreatorId = PsGetCurrentThreadClientId();
	ClientPort->CreatorId = Message->Header.ClientId;
	ExReleaseFastMutex(&IpcLock);

	// TODO: Support for ServerView/ClientView.

	Status = ObInsertObject(
		ServerPort,
		&Handle,
		0  // OpenFlags
	);

	if (FAILED(Status)) {
		ObDereferenceObject(ServerPort);
		goto Failure;
	}

	Status = MmSafeCopy(
		OutPortHandle,
		&Handle,
		sizeof(HANDLE),
		KeGetPreviousMode(),
		true  // VerifyDest
	);

	if (FAILED(Status)) {
		OSClose(Handle);
		ObDereferenceObject(ServerPort);
		goto Failure;
	}

	// Restore the connection message, but DON'T wake the client up yet.
	ExAcquireFastMutex(&IpcLock, false);

	if (!PortContext) {
		ServerPort->PortContext = (void*) (uintptr_t) Handle;
	}

	if (!ClientThread->ReplyMessageId && !IsListEmpty(&ClientThread->ReplyChainEntry))
	{
		ClientThread->ReplyMessage = Message;

		// transferring our reference over to ServerPort.
		ServerPort->ClientThread = ClientThread;
		ClientThread = NULL;

		ExReleaseFastMutex(&IpcLock);
	}
	else
	{
		ExReleaseFastMutex(&IpcLock);
		IpcFreeMessage(Message);
		Message = NULL;
	}

	ObDereferenceObject(ServerPort);

Failure:
	if (ClientThread && Message)
	{
		ExAcquireFastMutex(&IpcLock, false);

		bool Signal = false;
		if (!ClientThread->ReplyMessageId && !IsListEmpty(&ClientThread->ReplyChainEntry))
		{
			ClientThread->ReplyMessage = Message;
			ClientThread->ReplyMessageId = Message->Header.MessageId;
			Signal = true;
		}

		if (!ClientThread->IpcOnThreadExitCalled && !IsListEmpty(&ClientThread->ReplyChainEntry))
		{
			RemoveEntryList(&ClientThread->ReplyChainEntry);
			InitializeListHead(&ClientThread->ReplyChainEntry);
		}

		if (Signal) {
			KeReleaseSemaphore(&ClientThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
		}

		ExReleaseFastMutex(&IpcLock);
	}

	if (ClientThread) {
		ObDereferenceObject(ClientThread);
	}

	ObDereferenceObject(ClientProcess);
	return Status;
}

BSTATUS OSCompleteConnectPort(HANDLE PortHandle)
{
	PIPC_PORT Port;
	PETHREAD ClientThread;
	BSTATUS Status;

	Status = ObReferenceObjectByHandle(
		PortHandle,
		IpcPortObjectType,
		(void**) &Port
	);

	if (FAILED(Status)) {
		return Status;
	}

	if (Port->Type != PORT_TYPE_SERVER_COMMUNICATION)
	{
		ObDereferenceObject(Port);
		return STATUS_INVALID_PORT_HANDLE;
	}

	ExAcquireFastMutex(&IpcLock, false);

	if (!Port->ClientThread)
	{
		ExReleaseFastMutex(&IpcLock);
		ObDereferenceObject(Port);
		return STATUS_INVALID_PARAMETER;
	}

	ClientThread = Port->ClientThread;
	Port->ClientThread = NULL;

	// Perform the wakeup now.
	if (!ClientThread->IpcOnThreadExitCalled && !IsListEmpty(&ClientThread->ReplyChainEntry))
	{
		RemoveEntryList(&ClientThread->ReplyChainEntry);
		InitializeListHead(&ClientThread->ReplyChainEntry);
	}

	KeReleaseSemaphore(&ClientThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
	ExReleaseFastMutex(&IpcLock);

	ObDereferenceObject(ClientThread);
	ObDereferenceObject(Port);
	return STATUS_SUCCESS;
}
