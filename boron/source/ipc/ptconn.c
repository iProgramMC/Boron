/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptconn.c

Abstract:
	TBA

Author:
	iProgramInCpp - 30 December 2026
***/
#include "ipci.h"
#include <string.h>

// TODO: Support for ServerView/ClientView.
BSTATUS OSConnectPort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES InPortName,
	PPORT_VIEW InOutClientView,
	PREMOTE_PORT_VIEW OutServerView
)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES PortName;
	char* NameBuffer;
	PIPC_PORT ConnectionPort;
	PIPC_PORT ClientPort;
	PIPC_MESSAGE_ITEM Message;
	void* InitialParseObject;
	PIPC_CONNECTION_MESSAGE ConnectMessage;
	PETHREAD Thread;
	HANDLE Handle;

	NameBuffer = NULL;
	ConnectionPort = NULL;
	ClientPort = NULL;
	Message = NULL;
	InitialParseObject = NULL;

	Thread = PsGetCurrentThread();

	if (InOutClientView || OutServerView)
	{
		DbgPrint("IPC: TODO: Implement InOutClientView/OutServerView support!");
		return STATUS_UNIMPLEMENTED;
	}

	Status = MmSafeCopy(&PortName, InPortName, sizeof(PortName), KeGetPreviousMode(), false);
	if (FAILED(Status)) {
		return Status;
	}

	if (PortName.ObjectNameLength >= PAGE_SIZE) {
		return STATUS_INVALID_PARAMETER;
	}

	NameBuffer = MmAllocatePool(POOL_PAGED, PortName.ObjectNameLength + 1);
	if (!NameBuffer) {
		return STATUS_INSUFFICIENT_MEMORY;
	}

	NameBuffer[PortName.ObjectNameLength] = 0;
	Status = MmSafeCopy(NameBuffer, PortName.ObjectName, PortName.ObjectNameLength, KeGetPreviousMode(), false);
	if (FAILED(Status)) {
		goto Cleanup;
	}

	InitialParseObject = NULL;
	if (PortName.RootDirectory != HANDLE_NONE)
	{
		Status = ObReferenceObjectByHandle(PortName.RootDirectory, NULL, &InitialParseObject);
		if (FAILED(Status))
			goto Cleanup;
	}

	Status = ObReferenceObjectByName(
		NameBuffer,
		InitialParseObject,
		PortName.OpenFlags,
		IpcPortObjectType,
		NULL,  // ParseContext
		(void**) &ConnectionPort
	);

	if (InitialParseObject) {
		ObDereferenceObject(InitialParseObject);
	}

	if (FAILED(Status)) {
		goto Cleanup;
	}

	if (ConnectionPort->Type != PORT_TYPE_SERVER_CONNECTION) {
		Status = STATUS_INVALID_PORT_HANDLE;
		goto Cleanup;
	}

	if (ConnectionPort->Flags & PORT_FLAG_NAMELESS) {
		Status = STATUS_INVALID_PORT_HANDLE;
		goto Cleanup;
	}

	// Create a nameless port object, which will be our client port.
	Status = ObCreateObject(
		(void**) &ClientPort,
		NULL,   // ParentDirectory
		IpcPortObjectType,
		NULL,   // ObjectName
		OB_FLAG_NO_DIRECTORY,
		sizeof(IPC_PORT)
	);

	if (FAILED(Status)) {
		goto Cleanup;
	}

	memset(ClientPort, 0, sizeof(*ClientPort));

	ClientPort->Type = PORT_TYPE_CLIENT_COMMUNICATION;
	ClientPort->PortContext = NULL;
	ClientPort->ConnectionPort = ObReferenceObjectByPointer(ConnectionPort);
	ClientPort->ConnectedPort = NULL;
	IpcInitializeMessageQueue(&ClientPort->MessageQueue);
	InitializeListHead(&ClientPort->ReplyChainHead);

	// Allocate a message and send it off to the server, telling them that we're
	// trying to connect.
	Message = IpcAllocateMessage();
	if (!Message)
	{
		Status = STATUS_INSUFFICIENT_MEMORY;
		goto Cleanup;
	}

	Message->Header.ClientId = PsGetCurrentThreadClientId();
	Message->Header.DataLength = sizeof(IPC_CONNECTION_MESSAGE);
	Message->Header.HeaderLength = sizeof(PORT_MESSAGE);
	Message->Header.Type = IPC_MSG_CONNECTION_REQUEST;

	ConnectMessage = (void*) (Message->Data);
	ConnectMessage->ClientPort = NULL;

	Status = STATUS_SUCCESS;

	ExAcquireFastMutex(&IpcLock, false);

	if (ConnectionPort->Flags & PORT_FLAG_NAMELESS) {
		Status = STATUS_INVALID_PORT_HANDLE;
		ExReleaseFastMutex(&IpcLock);
		goto Cleanup;
	}

	Message->ReplyToThread = NULL;
	Message->Header.MessageId = IpcGetNextMessageId();

	InsertTailList(&ConnectionPort->MessageQueue.ReceiveHead, &Message->Entry);
	InsertTailList(&ConnectionPort->ReplyChainHead, &Thread->ReplyChainEntry);
	Thread->ReplyMessage = Message;
	Thread->ReplyMessageId = Message->Header.MessageId;

	ConnectMessage->ClientPort = ObReferenceObjectByPointer(ClientPort);

	KeReleaseSemaphore(&ConnectionPort->MessageQueue.Semaphore, 1, IPC_BOOST_LEVEL);
	ExReleaseFastMutex(&IpcLock);

	// Wait for a reply.
	Status = KeWaitForSingleObject(
		&Thread->ReplySemaphore,
		false, // Alertable
		TIMEOUT_INFINITE, // TimeoutMS
		KeGetPreviousMode() // WaitMode
	);

	ExAcquireFastMutex(&IpcLock, false);

	// Remove ourselves from the reply chain, if we're still in it.
	if (!IsListEmpty(&Thread->ReplyChainEntry))
	{
		RemoveEntryList(&Thread->ReplyChainEntry);
		InitializeListHead(&Thread->ReplyChainEntry);
	}

	// Either the server reused the same message slot, or didn't reply.
	// If they didn't reply, the ball's in their court to free it.
	ASSERT(Thread->ReplyMessage == Message || Thread->ReplyMessage == NULL);

	Message = Thread->ReplyMessage;
	Thread->ReplyMessage = NULL;
	Thread->ReplyMessageId = 0;
	if (Message)
	{
		if (!IsListEmpty(&Message->Entry))
		{
			RemoveEntryList(&Message->Entry);
			InitializeListHead(&Message->Entry);
		}
	}

	ExReleaseFastMutex(&IpcLock);

	// If the semaphore is signalled, consume it.
	if (FAILED(Status))
	{
		if (KeReadStateSemaphore(&Thread->ReplySemaphore)) {
			KeWaitForSingleObject(&Thread->ReplySemaphore, false, TIMEOUT_INFINITE, MODE_KERNEL);
		}
		goto Cleanup;
	}

	if (!Message)
	{
		Status = STATUS_CONNECTION_REFUSED;
		goto Cleanup;
	}

	// Received a message.
	if (!ClientPort->ConnectedPort)
	{
		// No connection port, we still failed.
		// (TODO: should we return a different status code if the port was unlinked?)
		Status = STATUS_CONNECTION_REFUSED;
		goto Cleanup;
	}

	Status = ObInsertObject(
		ClientPort,
		&Handle,
		PortName.OpenFlags
	);

	if (FAILED(Status)) {
		goto Cleanup;
	}

	ObDereferenceObject(ClientPort);
	ClientPort = NULL;

	Status = MmSafeCopy(
		OutPortHandle,
		&Handle,
		sizeof(HANDLE),
		KeGetPreviousMode(),
		true  // VerifyDest
	);

	if (FAILED(Status)) {
		OSClose(Handle);
	}

Cleanup:
	if (Message) {
		IpcFreeMessage(Message);
	}

	if (ClientPort) {
		ObDereferenceObject(ClientPort);
	}

	if (ConnectionPort) {
		ObDereferenceObject(ConnectionPort);
	}

	if (NameBuffer) {
		MmFreePool(NameBuffer);
	}
	return Status;
}
