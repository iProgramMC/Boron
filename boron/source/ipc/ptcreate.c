/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptcreate.c

Abstract:
	This module implements the OSCreatePort system service which allows
	a server process to create a port object to which clients can connect.

Author:
	iProgramInCpp - 28 December 2026
***/
#include "ipci.h"

static BSTATUS IpcInitializeServerPortObject(void* PortObjectV, void* Context)
{
	(void) Context;

	PIPC_PORT_OBJECT Port = PortObjectV;

	// Check if this port is nameless.
	bool NamelessPort = OBJECT_GET_HEADER(PortObjectV)->Flags & OB_FLAG_NO_DIRECTORY;
	Port->ConnectionPort = Port;
	Port->ConnectedPort = NULL;

	if (NamelessPort)
	{
		Port->Type = PORT_UNCONNECTED_COMMUNICATION;
		Port->ConnectedPort = Port;
	}
	else
	{
		Port->Type = PORT_SERVER_CONNECTION;
	}

	// Fill in the creater's information.
	Port->CreatorId.ProcessId = PsGetCurrentProcess()->ProcessId;
	Port->CreatorId.ThreadId = PsGetCurrentThread()->ThreadId;

	IpcInitializeMessageQueue(&Port->MessageQueue);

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
		sizeof(IPC_PORT_OBJECT),
		IpcInitializeServerPortObject,
		NULL,        // CreateContext
		POOL_PAGED,  // PoolFlag
		false        // TurstHandlePointer
	);
}
