/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptreply.c

Abstract:
	TBA

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"
#include <string.h>

BSTATUS OSReplyPort(HANDLE PortHandle, PPORT_MESSAGE ReplyMessage)
{
	BSTATUS Status;
	PIPC_PORT Port;
	PORT_MESSAGE CapturedReplyMessage;
	PETHREAD Thread = PsGetCurrentThread();

	Status = ObReferenceObjectByHandle(
		PortHandle,
		IpcPortObjectType,
		(void**) &Port
	);

	if (FAILED(Status)) {
		return Status;
	}

	Status = MmSafeCopy(&CapturedReplyMessage, ReplyMessage, sizeof(PORT_MESSAGE), KeGetPreviousMode(), false);
	if (FAILED(Status))
	{
		ObDereferenceObject(Port);
		return Status;
	}

	// Make sure it has a valid message ID, and validate other properties too.
	if (CapturedReplyMessage.MessageId == 0 ||
		CapturedReplyMessage.Type >= IPC_MSG_TYPE_COUNT ||
		CapturedReplyMessage.HeaderLength < sizeof(PORT_MESSAGE) ||
		CapturedReplyMessage.ClientId.ProcessId == 0)
	{
		ObDereferenceObject(Port);
		return STATUS_INVALID_PARAMETER;
	}

	if (CapturedReplyMessage.DataLength > PORT_MAX_MESSAGE_LENGTH_DATA)
	{
		ObDereferenceObject(Port);
		return STATUS_MESSAGE_TOO_LONG;
	}

	// Find the thread we need to send a reply to.
	PETHREAD ReplyThread = NULL;
	Status = PsLookupProcessThreadByClientId(&CapturedReplyMessage.ClientId, NULL, &ReplyThread);
	if (FAILED(Status))
	{
		ObDereferenceObject(Port);
		return Status;
	}

	// Allocate a message.
	PIPC_MESSAGE_ITEM Message = IpcAllocateMessage();
	if (!Message)
	{
		ObDereferenceObject(ReplyThread);
		ObDereferenceObject(Port);
		return STATUS_INSUFFICIENT_MEMORY;
	}

	ExAcquireFastMutex(&IpcLock, false);

	// Check if the referred to thread has a reply pending.
	if (ReplyThread->ReplyMessageId != CapturedReplyMessage.MessageId ||
		(ReplyThread->ReplyMessage && ReplyThread->ReplyMessage->Header.Type != IPC_MSG_REQUEST))
	{
		ExReleaseFastMutex(&IpcLock);
		IpcFreeMessage(Message);
		ObDereferenceObject(ReplyThread);
		ObDereferenceObject(Port);
		return STATUS_REPLY_MESSAGE_MISMATCH;
	}

	CLIENT_ID ClientId = PsGetThreadClientId(Thread);
	Status = IpcCopyMessageFromUser(
		Message,
		ReplyMessage,
		&ClientId,
		IPC_MSG_REPLY
	);

	if (FAILED(Status))
	{
		ExReleaseFastMutex(&IpcLock);
		IpcFreeMessage(Message);
		ObDereferenceObject(ReplyThread);
		ObDereferenceObject(Port);
		return Status;
	}

	Message->ReplyToThread = ObReferenceObjectByPointer(ReplyThread);

	ReplyThread->ReplyMessageId = 0;
	ReplyThread->ReplyMessage = Message;

	if (!ReplyThread->IpcOnThreadExitCalled && !IsListEmpty(&ReplyThread->ReplyChainEntry))
	{
		RemoveEntryList(&ReplyThread->ReplyChainEntry);
		InitializeListHead(&ReplyThread->ReplyChainEntry);
	}

	if (Thread->IsReceivedMessageIdValid &&
		Thread->ReceivedMessageId == CapturedReplyMessage.MessageId)
	{
		Thread->ReceivedMessageId = 0;
		Thread->IsReceivedMessageIdValid = false;
	}

	KeReleaseSemaphore(&ReplyThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
	ExReleaseFastMutex(&IpcLock);

	ObDereferenceObject(ReplyThread);
	ObDereferenceObject(Port);

	return STATUS_SUCCESS;
}

BSTATUS OSReplyWaitReceivePort(
	HANDLE PortHandle,
	void** OutPortContext,
	PPORT_MESSAGE InReplyMessage,
	PPORT_MESSAGE OutReceiveMessage,
	bool AlertableWait,
	int TimeoutMS
)
{
	BSTATUS Status;
	PIPC_PORT Port;
	PIPC_PORT ReceivePort, RetainedPort = NULL;
	PORT_MESSAGE CapturedReplyMessage;
	PETHREAD Thread = PsGetCurrentThread();

	Status = ObReferenceObjectByHandle(
		PortHandle,
		IpcPortObjectType,
		(void**) &Port
	);

	if (FAILED(Status)) {
		return Status;
	}

	if (InReplyMessage)
	{
		Status = MmSafeCopy(&CapturedReplyMessage, InReplyMessage, sizeof(PORT_MESSAGE), KeGetPreviousMode(), false);
		if (FAILED(Status))
		{
			ObDereferenceObject(Port);
			return Status;
		}

		// Make sure it has a valid message ID, and validate other properties too.
		if (CapturedReplyMessage.MessageId == 0 ||
			CapturedReplyMessage.Type >= IPC_MSG_TYPE_COUNT ||
			CapturedReplyMessage.HeaderLength < sizeof(PORT_MESSAGE) ||
			CapturedReplyMessage.ClientId.ProcessId == 0)
		{
			ObDereferenceObject(Port);
			return STATUS_INVALID_PARAMETER;
		}

		if (CapturedReplyMessage.DataLength > PORT_MAX_MESSAGE_LENGTH_DATA)
		{
			ObDereferenceObject(Port);
			return STATUS_MESSAGE_TOO_LONG;
		}
	}

	if (Port->Type == PORT_TYPE_CLIENT_COMMUNICATION)
	{
		ReceivePort = Port;
	}
	else if (Port->ConnectionPort == Port)
	{
		ReceivePort = Port;
		RetainedPort = ObReferenceObjectByPointer(ReceivePort);
	}
	else
	{
		ExAcquireFastMutex(&IpcLock, false);

		ReceivePort = Port->ConnectionPort;
		if (!ReceivePort) {
			ExReleaseFastMutex(&IpcLock);
			ObDereferenceObject(Port);
			return STATUS_PORT_DISCONNECTED;
		}

		RetainedPort = ObReferenceObjectByPointer(ReceivePort);
		ExReleaseFastMutex(&IpcLock);
	}

	if (InReplyMessage)
	{
		// Find the thread we need to send a reply to.
		PETHREAD ReplyThread = NULL;
		Status = PsLookupProcessThreadByClientId(&CapturedReplyMessage.ClientId, NULL, &ReplyThread);
		if (FAILED(Status))
		{
			ObDereferenceObject(Port);
			if (RetainedPort) ObDereferenceObject(RetainedPort);
			return Status;
		}

		// Allocate a message.
		PIPC_MESSAGE_ITEM Message = IpcAllocateMessage();
		if (!Message)
		{
			if (RetainedPort) ObDereferenceObject(RetainedPort);
			ObDereferenceObject(ReplyThread);
			ObDereferenceObject(Port);
			return STATUS_INSUFFICIENT_MEMORY;
		}

		ExAcquireFastMutex(&IpcLock, false);

		// Check if the referred to thread has a reply pending.
		if (ReplyThread->ReplyMessageId != CapturedReplyMessage.MessageId ||
			(ReplyThread->ReplyMessage && ReplyThread->ReplyMessage->Header.Type != IPC_MSG_REQUEST))
		{
			ExReleaseFastMutex(&IpcLock);
			IpcFreeMessage(Message);
			if (RetainedPort) ObDereferenceObject(RetainedPort);
			ObDereferenceObject(ReplyThread);
			ObDereferenceObject(Port);
			return STATUS_REPLY_MESSAGE_MISMATCH;
		}

		CLIENT_ID ClientId = PsGetThreadClientId(Thread);
		Status = IpcCopyMessageFromUser(
			Message,
			InReplyMessage,
			&ClientId,
			IPC_MSG_REPLY
		);

		if (FAILED(Status))
		{
			ExReleaseFastMutex(&IpcLock);
			IpcFreeMessage(Message);
			if (RetainedPort) ObDereferenceObject(RetainedPort);
			ObDereferenceObject(ReplyThread);
			ObDereferenceObject(Port);
			return Status;
		}

		Message->ReplyToThread = ObReferenceObjectByPointer(ReplyThread);

		ReplyThread->ReplyMessageId = 0;
		ReplyThread->ReplyMessage = Message;

		if (!ReplyThread->IpcOnThreadExitCalled && !IsListEmpty(&ReplyThread->ReplyChainEntry))
		{
			RemoveEntryList(&ReplyThread->ReplyChainEntry);
			InitializeListHead(&ReplyThread->ReplyChainEntry);
		}

		if (Thread->IsReceivedMessageIdValid &&
			Thread->ReceivedMessageId == CapturedReplyMessage.MessageId)
		{
			Thread->ReceivedMessageId = 0;
			Thread->IsReceivedMessageIdValid = false;
		}

		KeReleaseSemaphore(&ReplyThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
		ExReleaseFastMutex(&IpcLock);

		ObDereferenceObject(ReplyThread);
	}

	Status = KeWaitForSingleObject(
		&ReceivePort->MessageQueue.Semaphore,
		AlertableWait,
		TimeoutMS,
		KeGetPreviousMode()
	);

	if (FAILED(Status))
	{
		if (RetainedPort) ObDereferenceObject(RetainedPort);
		ObDereferenceObject(Port);
		return Status;
	}

	ExAcquireFastMutex(&IpcLock, false);

	// Check if we received anything.
	if (IsListEmpty(&ReceivePort->MessageQueue.ReceiveHead))
	{
		DbgPrint("Ipc: Got woken up to nothing at all!?");
		ExReleaseFastMutex(&IpcLock);

		if (RetainedPort) ObDereferenceObject(RetainedPort);
		ObDereferenceObject(Port);
		return STATUS_RECEIVE_UNSUCCESSFUL;
	}

	PIPC_MESSAGE_ITEM Message = CONTAINING_RECORD(
		RemoveHeadList(&ReceivePort->MessageQueue.ReceiveHead),
		IPC_MESSAGE_ITEM,
		Entry
	);
	InitializeListHead(&Message->Entry);

	Thread->ReceivedMessageId = Message->Header.MessageId;
	Thread->IsReceivedMessageIdValid = true;

	if (Message->Header.Type == IPC_MSG_CONNECTION_REQUEST)
	{
		ASSERT(Message->Header.DataLength >= sizeof(IPC_CONNECTION_MESSAGE));

		size_t ConnectionDataSize = Message->Header.DataLength - sizeof(IPC_CONNECTION_MESSAGE);
		size_t BackupSize = Message->Header.DataLength;

		// Mutate the data size before writing it back.  We hold the global IPC lock,
		// so it should be fine.
		Message->Header.DataLength = ConnectionDataSize;

		Status = MmSafeCopy(
			OutReceiveMessage,
			&Message->Header,
			sizeof(Message->Header),
			KeGetPreviousMode(),
			true // VerifyDest
		);

		Message->Header.DataLength = BackupSize;

		if (FAILED(Status))
			goto Cleanup;

		if (ConnectionDataSize)
		{
			Status = MmSafeCopy(
				OutReceiveMessage + 1,
				Message->Data + sizeof(IPC_CONNECTION_MESSAGE),
				ConnectionDataSize,
				KeGetPreviousMode(),
				true // VerifyDest
			);

			if (FAILED(Status))
				goto Cleanup;
		}

		if (OutPortContext)
		{
			Status = MmSafeCopy(
				OutPortContext,
				&Message->PortContext,
				sizeof(void*),
				KeGetPreviousMode(),
				true // VerifyDest
			);

			if (FAILED(Status))
				goto Cleanup;
		}

		// Don't free the Message pointer.  It'll be used in OSAcceptConnectPort.
		Message = NULL;
	}
	else if (Message->Header.Type != IPC_MSG_REPLY)
	{
		Status = MmSafeCopy(
			OutReceiveMessage,
			&Message->Header,
			sizeof(Message->Header),
			KeGetPreviousMode(),
			true
		);

		if (FAILED(Status))
			goto Cleanup;

		if (Message->Header.DataLength)
		{
			Status = MmSafeCopy(
				OutReceiveMessage + 1,
				Message->Data,
				Message->Header.DataLength,
				KeGetPreviousMode(),
				true
			);
		}

		if (FAILED(Status))
			goto Cleanup;

		if (OutPortContext)
		{
			Status = MmSafeCopy(
				OutPortContext,
				&Message->PortContext,
				sizeof(void*),
				KeGetPreviousMode(),
				true // VerifyDest
			);
		}
	}
	else
	{
		ASSERT(!"Not supposed to receive a reply message here");
	}

Cleanup:
	if (FAILED(Status) && Message && Message->Header.Type == IPC_MSG_CONNECTION_REQUEST)
	{
		// This connection request is associated with a thread, so de-associate it now.
		PETHREAD ClientThread = Message->ReplyToThread;
		ASSERT(ClientThread && ClientThread->ReplyMessage == Message);

		ClientThread->ReplyMessage = NULL;
		ClientThread->ReplyMessageId = 0;
		KeReleaseSemaphore(&ClientThread->ReplySemaphore, 1, IPC_BOOST_LEVEL);
	}

	ExReleaseFastMutex(&IpcLock);

	if (Message != NULL) {
		IpcFreeMessage(Message);
	}

	if (RetainedPort) ObDereferenceObject(RetainedPort);
	ObDereferenceObject(Port);
	return Status;
}

BSTATUS OSReplyWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE InOutReplyMessage,
	bool Alertable,
	int TimeoutMS
)
{
	// TODO: Not needed for now.
	DbgPrint("OSReplyWaitReplyPort: Unimplemented");

	(void) PortHandle;
	(void) InOutReplyMessage;
	(void) Alertable;
	(void) TimeoutMS;

	return STATUS_UNIMPLEMENTED;
}
