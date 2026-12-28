/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	portapi.c

Abstract:
	This module defines the user-facing port system service APIs.

Author:
	iProgramInCpp - 28 December 2026
***/
#include <ipc.h>

// NOTE: Every buffer passed into an OUT PPORT_MESSAGE parameter should be of size
// PORT_MAX_MESSAGE_LENGTH.  Prefer using a PORT_MESSAGE_BUFFER object.

BSTATUS OSCreatePort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	uint32_t MaxConnectionInfoLength,
	uint32_t MaxMessageLength
)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSListenPort(
	HANDLE PortHandle,
	PPORT_MESSAGE OutConnectionRequest,
	bool Alertable,
	int TimeoutMS
)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSConnectPort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES PortName,
	PPORT_VIEW InOutClientView,
	PREMOTE_PORT_VIEW OutServerView,
	size_t* OutMaxMessageLength,
	bool AlertableWait,
	int TimeoutMS
)
{
	return STATUS_UNIMPLEMENTED;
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
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSCompleteConnectPort(HANDLE PortHandle)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSRequestPort(HANDLE PortHandle, PPORT_MESSAGE RequestMessage)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSRequestWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage,
	PPORT_MESSAGE OutReplyMessage,
	bool Alertable,
	int TimeoutMS
)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSReplyPort(HANDLE PortHandle, PPORT_MESSAGE ReplyMessage)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSReplyWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE InOutReplyMessage,
	bool Alertable,
	int TimeoutMS
)
{
	return STATUS_UNIMPLEMENTED;
}

BSTATUS OSReplyWaitReceivePort(
	HANDLE PortHandle,
	void** OutPortContext,
	PPORT_MESSAGE InReplyMessage,
	PPORT_MESSAGE OutReceiveMessage,
	bool Alertable,
	int TimeoutMS
)
{
	return STATUS_UNIMPLEMENTED;
}
