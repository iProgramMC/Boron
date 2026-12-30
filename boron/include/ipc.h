/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ipc.h

Abstract:
	This header file contains declarations for the Boron local
	interprocess communication (IPC) port object and its interfaces.

Author:
	iProgramInCpp - 13 June 2026
***/
#pragma once

#include <mm.h>
#include <ps.h>
#include <ipcs.h>

typedef struct tagIPC_PORT IPC_PORT, *PIPC_PORT;

typedef struct tagIPC_MESSAGE_ITEM IPC_MESSAGE_ITEM, *PIPC_MESSAGE_ITEM;

struct tagIPC_MESSAGE_ITEM
{
	LIST_ENTRY Entry;
	void* PortContext;
	PETHREAD ReplyToThread;
	PIPC_PORT SenderPort;
	PORT_MESSAGE Header;
	char Data[PORT_MAX_MESSAGE_LENGTH_DATA];
};

static_assert(sizeof(IPC_MESSAGE_ITEM) == PORT_MAX_MESSAGE_LENGTH_TOTAL, "hey, fix it.");
static_assert(sizeof(IPC_MESSAGE_ITEM_HEADER) + sizeof(PORT_MESSAGE_BUFFER) == PORT_MAX_MESSAGE_LENGTH_TOTAL, "hey, fix it.");

typedef struct
{
	KSEMAPHORE Semaphore;
	LIST_ENTRY ReceiveHead;
}
IPC_MESSAGE_QUEUE, *PIPC_MESSAGE_QUEUE;

typedef struct
{
	PIPC_PORT ClientPort;
}
IPC_CONNECTION_MESSAGE, *PIPC_CONNECTION_MESSAGE;

#define PORT_FLAG_NAMELESS (1 << 0)

struct tagIPC_PORT
{
	uint8_t Type;
	uint8_t Spare0;
	uint16_t Flags;

	void* PortContext;

	// Points to a port with PORT_TYPE_SERVER_CONNECTION, which is the central
	// port.  Tracked as an extra reference to it, unless this IS the central
	// connection port.
	PIPC_PORT ConnectionPort;

	// If this port's type is PORT_TYPE_CLIENT_COMMUNICATION, it points to the
	// corresponding port on the server's side.
	// If this port's type is PORT_TYPE_SERVER_COMMUNICATION, it points to the
	// corresponding port on the client's side.
	// Otherwise, is NULL.
	PIPC_PORT ConnectedPort;

	// Valid for PORT_TYPE_SERVER_COMMUNICATION, and only between
	// OSAcceptConnectPort and OSCompleteConnectPort.
	PETHREAD ClientThread;

	// Valid for PORT_TYPE_SERVER_CONNECTION.  This is a strong reference
	// to the owner process.
	PEPROCESS ServerProcess;

	IPC_MESSAGE_QUEUE MessageQueue;

	// List of threads waiting for a reply.
	LIST_ENTRY ReplyChainHead;

	// Creator's client ID.
	CLIENT_ID CreatorId;
};

#ifdef KERNEL

bool IpcInitSystem();

void IpcOnThreadExit(PETHREAD Thread);

#endif

BSTATUS OSCreatePort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES ObjectAttributes
);

BSTATUS OSConnectPort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES InPortName,
	PPORT_VIEW InOutClientView,
	PREMOTE_PORT_VIEW OutServerView
);

BSTATUS OSAcceptConnectPort(
	PHANDLE OutPortHandle,
	void* PortContext,
	PPORT_MESSAGE ConnectionRequest,
	bool AcceptConnection,
	PPORT_VIEW InOutServerView,
	PREMOTE_PORT_VIEW OutClientView
);

BSTATUS OSCompleteConnectPort(
	HANDLE PortHandle
);

BSTATUS OSListenPort(
	HANDLE PortHandle,
	PPORT_MESSAGE OutConnectionRequest,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSRequestPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage
);

BSTATUS OSRequestWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage,
	PPORT_MESSAGE OutReplyMessage,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE ReplyMessage
);

BSTATUS OSReplyWaitReceivePort(
	HANDLE PortHandle,
	void** OutPortContext,
	PPORT_MESSAGE InReplyMessage,
	PPORT_MESSAGE OutReceiveMessage,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSReplyWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE InOutReplyMessage,
	bool Alertable,
	int TimeoutMS
);
