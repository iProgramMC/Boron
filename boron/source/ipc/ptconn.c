/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptconn.c

Abstract:
	This module implements the OSConnectPort system service which allows
	a client process to request a connection to a port.

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"
#include <ex/internal.h>
#include <string.h>
#include <mm/types.h>

BSTATUS OSConnectPort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES InPortName,
	PPORT_VIEW InOutClientView,
	PREMOTE_PORT_VIEW OutServerView,
	size_t* OutMaxMessageLength,
	bool AlertableWait,
	int TimeoutMS
)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES PortName;
	PIPC_PORT_OBJECT ServerPort;
	PIPC_PORT_OBJECT ClientPort;
	bool CopyAttributes;
	PORT_VIEW CapturedClientView;
	void* InitialParseObject;
	PMMSECTION SectionToMap;
	PIPC_PORT_MESSAGE Message;
	PIPC_CONNECT_REQUEST_DATA ConnectRequest;

	if (!InPortName) {
		return STATUS_INVALID_PARAMETER;
	}

	if (InOutClientView)
	{
		Status = MmSafeCopy(
			&CapturedClientView,
			InOutClientView,
			sizeof(PORT_VIEW),
			KeGetPreviousMode(),
			false // VerifyDest
		);
		if (FAILED(Status)) {
			return Status;
		}
	}

	CopyAttributes = KeGetPreviousMode() == MODE_USER;
	if (CopyAttributes)
	{
		Status = ExCopySafeObjectAttributes(&PortName, InPortName, false);
		if (FAILED(Status)) {
			return Status;
		}
	}
	else
	{
		PortName = *InPortName;
	}

	if (KeGetPreviousMode() == MODE_USER)
	{
		PortName.OpenFlags |= OB_OPEN_USER_MODE;
	}

	if (PortName.OpenFlags & OB_OPEN_DUPLICATE_ON_FORK)
	{
		DbgPrint("Ipc: Cannot open ports with DUPLICATE_ON_FORK.");
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Fail;
	}

	InitialParseObject = NULL;

	if (PortName.RootDirectory != HANDLE_NONE)
	{
		Status = ObReferenceObjectByHandle(PortName.RootDirectory, NULL, &InitialParseObject);
		if (FAILED(Status))
			return Status;
	}

	ServerPort = NULL;
	ClientPort = NULL;
	Status = ObReferenceObjectByName(
		PortName.ObjectName,
		NULL,    // InitialParseObject
		PortName.OpenFlags,
		IpcPortObjectType,
		NULL,    // ParseContext
		(void**) &ServerPort
	);

	ObDereferenceObject(InitialParseObject);

	if (FAILED(Status))
	{
		DbgPrint("Ipc: Failed to open port '%s': %s", PortName.ObjectName, RtlGetStatusString(Status));
		goto Fail;
	}

	if (ServerPort->Type != PORT_SERVER_CONNECTION)
	{
		DbgPrint("Ipc: Port at %s is NOT a server connection port.", PortName.ObjectName);
		Status = STATUS_INVALID_PORT_HANDLE;
		goto Fail2;
	}

	// Create a client communication port object.
	Status = ObCreateObject(
		(void**) &ClientPort,
		NULL,     // ParentDirectory
		IpcPortObjectType,
		NULL,     // ObjectName
		OB_FLAG_NO_DIRECTORY,
		sizeof(IPC_PORT_OBJECT) // BodySize
	);

	if (FAILED(Status)) {
		DbgPrint("Ipc: Cannot allocate client comm port.");
		goto Fail;
	}

	memset(ClientPort, 0, sizeof(IPC_PORT_OBJECT));

	ClientPort->Type = PORT_CLIENT_COMMUNICATION;
	ClientPort->ConnectionPort = ObReferenceObjectByPointer(ServerPort);
	ClientPort->MaxMessageLength = ServerPort->MaxMessageLength;

	InitializeListHead(&ClientPort->ReplyChainHead);
	InitializeListHead(&ClientPort->DataInfoChainHead);

	IpcInitializeMessageQueue(&ClientPort->MessageQueue);

	// The client provided us with a section to map.
	SectionToMap = NULL;
	if (InOutClientView)
	{
		Status = ObReferenceObjectByHandle(
			CapturedClientView.SectionHandle,
			MmSectionObjectType,
			(void**) &SectionToMap
		);

		if (FAILED(Status)) {
			DbgPrint("Ipc: Cannot dereference section handle: %s", RtlGetStatusString(Status));
			goto Fail2;
		}

		// Map this section into the client's address space.
		ClientPort->ClientSectionBase = NULL;
		Status = MmMapViewOfObject(
			CapturedClientView.SectionHandle,
			&ClientPort->ClientSectionBase,
			CapturedClientView.ViewSize,
			MEM_COMMIT,
			CapturedClientView.SectionOffset,
			PAGE_READ | PAGE_WRITE
		);

		if (FAILED(Status)) {
			DbgPrint("Ipc: Cannot dereference section handle: %s", RtlGetStatusString(Status));
			ObDereferenceObject(SectionToMap);
			SectionToMap = NULL;
			goto Fail2;
		}

		// Round the section offset to the nearest page, to maintain the same alignment
		CapturedClientView.SectionOffset &= ~(PAGE_SIZE - 1);

		CapturedClientView.ViewBase = ClientPort->ClientSectionBase;

		// Remember the process we mapped this stuff into.
		ClientPort->SectionsMappedInProcess = ObReferenceObjectByPointer(PsGetCurrentProcess());
	}

	// Allocate a message.
	Message = IpcAllocateMessage();
	if (FAILED(Message))
	{
		DbgPrint("Ipc: Cannot allocate message.");
		Status = STATUS_INSUFFICIENT_MEMORY;
		goto Fail3;
	}

	ConnectRequest = (PIPC_CONNECT_REQUEST_DATA) Message->Data;

	if (InOutClientView)
	{
		memset(&ConnectRequest->ServerPortView, 0, sizeof(REMOTE_PORT_VIEW));
		ConnectRequest->ClientPortView = CapturedClientView;
	}
	else
	{
		memset(ConnectRequest, 0, sizeof (*ConnectRequest));
	}

	ConnectRequest->ClientPort = NULL;
	ConnectRequest->SectionToMap = SectionToMap;

	Message->Header.Length = sizeof(PORT_MESSAGE) + sizeof(IPC_CONNECT_REQUEST_DATA);
	Message->Header.HeaderLength = sizeof(PORT_MESSAGE);
	Message->Header.Type = IPC_MSG_CONNECTION_REQUEST;
	Message->Header.ClientId = PsGetCurrentThreadClientId();
	Message->RepliedToThread = NULL;

	Status = STATUS_SUCCESS;

	ExAcquireFastMutex(&IpcLock, false);

	// Check if somebody already deleted the port.
	if (ServerPort->Flags & PORT_FLAGS_NAMELESS)
	{
		DbgPrint("Ipc: Tried to access port while it was being deleted");
		Status = STATUS_NAME_NOT_FOUND;
	}
	else
	{
		Message->ClientPort = ObReferenceObjectByPointer(ClientPort);

		IpcPushMessage(
			Message,
			&ServerPort->MessageQueue,
			PsGetCurrentThread()
		);
	}

	ExReleaseFastMutex(&IpcLock);


Fail3:
	if (SectionToMap) {
		ObDereferenceObject(SectionToMap);
	}

Fail2:
	if (ClientPort) {
		ObDereferenceObject(ClientPort);
	}

	if (ServerPort) {
		ObDereferenceObject(ServerPort);
	}

Fail:
	if (CopyAttributes) {
		ExDisposeCopiedObjectAttributes(&PortName);
	}

	return Status;
}
