/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptcreate.c

Abstract:
	TBA

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"
#include <string.h>

static BSTATUS IpcInitializeServerPortObject(void* PortObjectV, void* Context)
{
	(void) Context;

	PIPC_PORT Port = PortObjectV;

	// Check if this port is nameless.
	bool NamelessPort = OBJECT_GET_HEADER(PortObjectV)->Flags & OB_FLAG_NO_DIRECTORY;
	if (NamelessPort) {
		DbgPrint("Ipc: Tried to create a nameless port");
		return STATUS_INVALID_PARAMETER;
	}

	memset(Port, 0, sizeof (*Port));

	Port->Type = PORT_TYPE_SERVER_CONNECTION;
	Port->Flags = 0;
	Port->PortContext = NULL;
	Port->ConnectionPort = Port;
	Port->ConnectedPort = NULL;

	Port->ClientThread = NULL;
	Port->ServerProcess = ObReferenceObjectByPointer(PsGetCurrentProcess());

	// Fill in the creater's information.
	Port->CreatorId = PsGetCurrentThreadClientId();

	IpcInitializeMessageQueue(&Port->MessageQueue);

	InitializeListHead(&Port->ReplyChainHead);

	return STATUS_SUCCESS;
}

BSTATUS OSCreatePort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES ObjectAttributes
)
{
	return ExCreateObjectUserCall(
		OutPortHandle,
		ObjectAttributes,
		IpcPortObjectType,
		sizeof(IPC_PORT),
		IpcInitializeServerPortObject,
		NULL,        // CreateContext
		POOL_PAGED,  // PoolFlag
		false        // TurstHandlePointer
	);
}
