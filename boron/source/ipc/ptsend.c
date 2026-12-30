/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptsend.c

Abstract:
	TBA

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"
#include <string.h>

static uint32_t IpcpNextMessageId = 1;

uint32_t IpcGetNextMessageId()
{
	uint32_t Id = IpcpNextMessageId++;

	// never use a message ID of 0.
	// note: this is safe since we have the IPC lock acquired.
	if (IpcpNextMessageId == 0) {
		IpcpNextMessageId = 1;
	}

	return Id;
}

BSTATUS IpcCopyMessageFromUser(
	PIPC_MESSAGE_ITEM Message,
	PPORT_MESSAGE FromMessage,
	PCLIENT_ID ClientId,
	uint32_t Type
)
{
	bool Try = KeGetPreviousMode() == MODE_USER;
	BSTATUS Status;
	memset(Message, 0, sizeof *Message);
	InitializeListHead(&Message->Entry);

	// Copy the header.
	const char* SourceBuffer;
	if (!Try)
	{
		SourceBuffer = (const char*)FromMessage + FromMessage->HeaderLength;
		memcpy(&Message->Header, FromMessage, sizeof(*FromMessage));
	}
	else
	{
		Status = MmSafeCopy(&Message->Header, FromMessage, sizeof(Message->Header), KeGetPreviousMode(), false);
		if (FAILED(Status)) {
			return Status;
		}

		SourceBuffer = (const char*)FromMessage + Message->Header.HeaderLength;
	}

	// Verify the header's integrity.
	if (Message->Header.HeaderLength < sizeof(PORT_MESSAGE)) {
		return STATUS_INVALID_PARAMETER;
	}

	if (Message->Header.DataLength >= sizeof(Message->Data)) {
		return STATUS_MESSAGE_TOO_LONG;
	}

	if (!Try)
	{
		memcpy(Message->Data, SourceBuffer, FromMessage->DataLength);
		Message->Header.HeaderLength = sizeof(Message->Header);
	}
	else
	{
		Message->Header.HeaderLength = sizeof(Message->Header);

		Status = MmSafeCopy(Message->Data, SourceBuffer, Message->Header.DataLength, KeGetPreviousMode(), false);
		if (FAILED(Status)) {
			return Status;
		}
	}

	if (ClientId) {
		Message->Header.ClientId = *ClientId;
	}

	if (Type != IPC_MSG_UNDEFINED) {
		Message->Header.Type = Type;
	}

	return STATUS_SUCCESS;
}

BSTATUS IpcCopyMessageToUser(
	PIPC_MESSAGE_ITEM Message,
	PPORT_MESSAGE ToMessage
)
{
	BSTATUS Status;
	Message->Header.HeaderLength = sizeof(Message->Header);

	Status = MmSafeCopy(
		ToMessage,
		&Message->Header,
		sizeof(PORT_MESSAGE),
		KeGetPreviousMode(),
		true // VerifyDest
	);

	if (FAILED(Status)) {
		return Status;
	}

	return MmSafeCopy(
		ToMessage + 1,
		Message->Data,
		Message->Header.DataLength,
		KeGetPreviousMode(),
		true // VerifyDest
	);
}

static BSTATUS IpcpDetermineDestinationPort(
	PIPC_PORT Port,
	PIPC_PORT* OutDestinationPort,
	PIPC_PORT* OutReplyPort,
	PIPC_PORT* OutRetainedPort1,
	PIPC_PORT* OutRetainedPort2,
	void** OutPortContext
)
{
	PIPC_PORT DestinationPort = NULL;
	PIPC_PORT ReplyPort = NULL;
	PIPC_PORT RetainedPort1 = NULL;
	PIPC_PORT RetainedPort2 = NULL;
	void* PortContext = NULL;

	// Determine the destination port for this message.
	switch (Port->Type)
	{
		case PORT_TYPE_UNCONNECTED_COMMUNICATION:
			RetainedPort1 = Port->ConnectionPort;
			ReplyPort = DestinationPort = Port->ConnectionPort;
			break;

		case PORT_TYPE_SERVER_CONNECTION:
			ReplyPort = DestinationPort = Port;
			break;

		case PORT_TYPE_SERVER_COMMUNICATION:
			RetainedPort1 = Port->ConnectedPort;
			ReplyPort = DestinationPort = Port->ConnectedPort;
			break;

		case PORT_TYPE_CLIENT_COMMUNICATION:
			if (!Port->ConnectedPort) {
				return STATUS_PORT_DISCONNECTED;
			}

			RetainedPort1 = Port->ConnectionPort;
			RetainedPort2 = Port->ConnectedPort;
			ReplyPort = Port->ConnectedPort;
			DestinationPort = Port->ConnectionPort;
			PortContext = Port->ConnectedPort->PortContext;
			break;

		default:
			ASSERT(!"Unrecognized port type!");
			return STATUS_INVALID_PORT_HANDLE;
	}

	if (!DestinationPort) {
		return STATUS_PORT_DISCONNECTED;
	}

	*OutRetainedPort1 = ObReferenceObjectByPointer(RetainedPort1);
	*OutRetainedPort2 = ObReferenceObjectByPointer(RetainedPort2);

	*OutDestinationPort = DestinationPort;
	*OutReplyPort = ReplyPort;
	*OutPortContext = PortContext;
	return STATUS_SUCCESS;
}

BSTATUS IpcRequestPortEx(
	PIPC_PORT Port,
	PPORT_MESSAGE RequestMessage,
	bool EnsureIsDatagram
)
{
	BSTATUS Status;
	PIPC_PORT DestinationPort = NULL;
	PIPC_PORT ReplyPort = NULL;
	PIPC_PORT RetainedPort1 = NULL, RetainedPort2 = NULL;
	void* PortContext = NULL;

	PETHREAD Thread = PsGetCurrentThread();

	// Copy the message in question.
	PIPC_MESSAGE_ITEM Message = IpcAllocateMessage();
	if (!Message) {
		return STATUS_INSUFFICIENT_MEMORY;
	}

	Message->PortContext = NULL;

	CLIENT_ID ClientId = PsGetThreadClientId(Thread);
	Status = IpcCopyMessageFromUser(
		Message,
		RequestMessage,
		&ClientId,
		IPC_MSG_UNDEFINED
	);
	if (FAILED(Status)) {
		IpcFreeMessage(Message);
		return Status;
	}

	// Ensure that the fields are valid.
	if (EnsureIsDatagram) {
		Message->Header.Type = IPC_MSG_DATAGRAM;
	}

	if (Message->Header.Type >= IPC_MSG_TYPE_COUNT || Message->Header.Type == IPC_MSG_UNDEFINED) {
		IpcFreeMessage(Message);
		return STATUS_INVALID_PARAMETER;
	}

	ExAcquireFastMutex(&IpcLock, false);

	Status = IpcpDetermineDestinationPort(
		Port,
		&DestinationPort,
		&ReplyPort,
		&RetainedPort1,
		&RetainedPort2,
		&PortContext
	);

	if (FAILED(Status))
	{
		DbgPrint("%s: Failed to determine dest queue: %s", __func__, RtlGetStatusString(Status));
		IpcFreeMessage(Message);
		ExReleaseFastMutex(&IpcLock);
		return STATUS_PORT_DISCONNECTED;
	}

	Message->PortContext = PortContext;
	Message->ReplyToThread = NULL;
	Message->SenderPort = ObReferenceObjectByPointer(Port);
	Message->Header.MessageId = IpcGetNextMessageId();

	// do not provide a message ID for this thread, because we aren't waiting for a reply.
	Thread->ReplyMessageId = 0;

	InsertTailList(&DestinationPort->MessageQueue.ReceiveHead, &Message->Entry);
	KeReleaseSemaphore(&DestinationPort->MessageQueue.Semaphore, 1, IPC_BOOST_LEVEL);
	ExReleaseFastMutex(&IpcLock);

	if (RetainedPort1) ObDereferenceObject(RetainedPort1);
	if (RetainedPort2) ObDereferenceObject(RetainedPort2);

	return STATUS_SUCCESS;
}

// NOTE: The size of the ReplyMessage buffer MUST be equal to PORT_MAX_MESSAGE_LENGTH_TOTAL.
BSTATUS IpcRequestWaitReplyPortEx(
	PIPC_PORT Port,
	PPORT_MESSAGE RequestMessage,
	PPORT_MESSAGE OutReplyMessage,
	bool EnsureIsRequest,
	bool AlertableWait,
	int TimeoutMS
)
{
	BSTATUS Status;
	PIPC_PORT DestinationPort = NULL;
	PIPC_PORT ReplyPort = NULL;
	PIPC_PORT RetainedPort1 = NULL, RetainedPort2 = NULL;
	void* PortContext = NULL;

	PETHREAD Thread = PsGetCurrentThread();

	// Copy the message in question.
	PIPC_MESSAGE_ITEM Message = IpcAllocateMessage();
	if (!Message) {
		return STATUS_INSUFFICIENT_MEMORY;
	}

	Message->PortContext = NULL;

	CLIENT_ID ClientId = PsGetThreadClientId(Thread);
	Status = IpcCopyMessageFromUser(
		Message,
		RequestMessage,
		&ClientId,
		IPC_MSG_UNDEFINED
	);
	if (FAILED(Status)) {
		IpcFreeMessage(Message);
		return Status;
	}

	// Ensure that the fields are valid.
	if (EnsureIsRequest) {
		Message->Header.Type = IPC_MSG_REQUEST;
	}

	if (Message->Header.Type >= IPC_MSG_TYPE_COUNT || Message->Header.Type == IPC_MSG_UNDEFINED) {
		IpcFreeMessage(Message);
		return STATUS_INVALID_PARAMETER;
	}

	if (Message->Header.HeaderLength < sizeof(PORT_MESSAGE)) {
		IpcFreeMessage(Message);
		return STATUS_INVALID_PARAMETER;
	}

	ExAcquireFastMutex(&IpcLock, false);

	Status = IpcpDetermineDestinationPort(
		Port,
		&DestinationPort,
		&ReplyPort,
		&RetainedPort1,
		&RetainedPort2,
		&PortContext
	);

	if (FAILED(Status))
	{
		DbgPrint("%s: Failed to determine dest queue: %s", __func__, RtlGetStatusString(Status));
		ExReleaseFastMutex(&IpcLock);
		IpcFreeMessage(Message);
		return STATUS_PORT_DISCONNECTED;
	}

	Message->PortContext = PortContext;
	Message->ReplyToThread = NULL;
	Message->SenderPort = ObReferenceObjectByPointer(Port);
	Message->Header.MessageId = IpcpNextMessageId++;

	// never use a message ID of 0.
	// note: this is safe since we have the IPC lock acquired.
	if (IpcpNextMessageId == 0) {
		IpcpNextMessageId = 1;
	}

	Thread->ReplyMessageId = Message->Header.MessageId;

	// append the message to the destination port's queue,
	// and add this thread to the reply chain of the dest port.
	InsertTailList(&DestinationPort->MessageQueue.ReceiveHead, &Message->Entry);
	InsertTailList(&ReplyPort->ReplyChainHead, &Thread->ReplyChainEntry);
	KeReleaseSemaphore(&DestinationPort->MessageQueue.Semaphore, 1, IPC_BOOST_LEVEL);
	ExReleaseFastMutex(&IpcLock);

	// Now, wait for the semaphore.
	Status = KeWaitForSingleObject(
		&Thread->ReplySemaphore,
		AlertableWait,
		TimeoutMS,
		KeGetPreviousMode()
	);

	ExAcquireFastMutex(&IpcLock, false);

	// Ensure this semaphore isn't signaled.  This is so that we don't get an early exit
	// the next time we wait on that semaphore.
	if (KeReadStateSemaphore(&Thread->ReplySemaphore)) {
		KeWaitForSingleObject(&Thread->ReplySemaphore, false, TIMEOUT_INFINITE, MODE_KERNEL);
	}

	PIPC_MESSAGE_ITEM ReplyMessage = Thread->ReplyMessage;
	Thread->ReplyMessage = NULL;
	Thread->ReplyMessageId = 0;

	// Remove the thread from the reply chain, in case we weren't woken up due to a reply.
	if (!IsListEmpty(&Thread->ReplyChainEntry)) {
		RemoveEntryList(&Thread->ReplyChainEntry);
		InitializeListHead(&Thread->ReplyChainEntry);
	}

	ExReleaseFastMutex(&IpcLock);

	if (FAILED(Status))
	{
		if (ReplyMessage)
		{
			DbgPrint("Ipc: Wait failed, discarding reply message");
			IpcFreeMessage(ReplyMessage);
		}

		if (RetainedPort1) ObDereferenceObject(RetainedPort1);
		if (RetainedPort2) ObDereferenceObject(RetainedPort2);
		return Status;
	}

	// We were woken up to a reply, but let's see if the reply is there.
	if (!ReplyMessage)
	{
		DbgPrint("Ipc: Reply lost");
		if (RetainedPort1) ObDereferenceObject(RetainedPort1);
		if (RetainedPort2) ObDereferenceObject(RetainedPort2);
		return STATUS_REPLY_LOST;
	}

	Status = IpcCopyMessageToUser(
		ReplyMessage,
		OutReplyMessage
	);

	IpcFreeMessage(ReplyMessage);

	if (RetainedPort1) ObDereferenceObject(RetainedPort1);
	if (RetainedPort2) ObDereferenceObject(RetainedPort2);
	return Status;
}

BSTATUS IpcRequestPort(
	PIPC_PORT Port,
	PPORT_MESSAGE RequestMessage
)
{
	return IpcRequestPortEx(
		Port,
		RequestMessage,
		false  // EnsureIsDatagram
	);
}

BSTATUS OSRequestPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage
)
{
	PIPC_PORT Port;
	BSTATUS Status;

	Status = ObReferenceObjectByHandle(
		PortHandle,
		IpcPortObjectType,
		(void**) &Port
	);

	if (FAILED(Status)) {
		return Status;
	}

	Status = IpcRequestPortEx(
		Port,
		RequestMessage,
		true // EnsureIsDatagram
	);

	ObDereferenceObject(Port);

	return Status;
}

BSTATUS OSRequestWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage,
	PPORT_MESSAGE OutReplyMessage,
	bool AlertableWait,
	int TimeoutMS
)
{
	PIPC_PORT Port;
	BSTATUS Status;

	Status = ObReferenceObjectByHandle(
		PortHandle,
		IpcPortObjectType,
		(void**) &Port
	);

	if (FAILED(Status)) {
		return Status;
	}

	Status = IpcRequestWaitReplyPortEx(
		Port,
		RequestMessage,
		OutReplyMessage,
		true, // EnsureIsRequest
		AlertableWait,
		TimeoutMS
	);

	ObDereferenceObject(Port);

	return Status;
}
