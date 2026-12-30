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

#ifdef IS_64_BIT
#define PORT_MAX_MESSAGE_LENGTH_TOTAL (512)
#else
#define PORT_MAX_MESSAGE_LENGTH_TOTAL (256)
#endif

#define PORT_MAX_MESSAGE_LENGTH_DATA \
	(PORT_MAX_MESSAGE_LENGTH_TOTAL - sizeof(PORT_MESSAGE) - sizeof(IPC_MESSAGE_ITEM_HEADER))

enum
{
	IPC_MSG_UNDEFINED,
	IPC_MSG_REQUEST,
	IPC_MSG_REPLY,
	IPC_MSG_DATAGRAM,
	IPC_MSG_DISCONNECT_CLEAN,
	IPC_MSG_DISCONNECT_UNCLEAN,
	IPC_MSG_CONNECTION_REQUEST,
	IPC_MSG_CONNECTION_REFUSED,
	IPC_MSG_TYPE_COUNT,
};

enum
{
	PORT_TYPE_SERVER_CONNECTION,
	PORT_TYPE_UNCONNECTED_COMMUNICATION,
	PORT_TYPE_SERVER_COMMUNICATION,
	PORT_TYPE_CLIENT_COMMUNICATION
};

#define PORT_FLAG_NAMELESS (1 << 0)

typedef struct
{
	uint8_t HeaderLength;
	uint8_t Type;
	uint16_t DataLength;
	uint32_t MessageId;
	CLIENT_ID ClientId;
}
PORT_MESSAGE, *PPORT_MESSAGE;

typedef struct
{
	uintptr_t Opaque[5];
}
IPC_MESSAGE_ITEM_HEADER, *PIPC_MESSAGE_ITEM_HEADER;

typedef struct
{
	PORT_MESSAGE Header;
	char Data[PORT_MAX_MESSAGE_LENGTH_DATA];
}
PORT_MESSAGE_BUFFER, *PPORT_MESSAGE_BUFFER;

// This structure describes a locally provided section for IPC.
//
// If provided, both the server and the client will have a part of this section mapped,
// and their views will be filled in in this struct, too.
typedef struct
{
	// Locally provided section handle.
	HANDLE SectionHandle;
	// Locally provided section offset.
	uint64_t SectionOffset;
	// Locally provided size of the view within the section.
	size_t ViewSize;

	// After a successful connection, this field receives the base address of the
	// mapped view, within the requestor's address space.
	void* ViewBase;
	// Ditto, but inside the receiver's remote address space.  This should only be used
	// to calculate addresses meaningful to the receiver.
	uintptr_t ViewRemoteBase;
}
PORT_VIEW, *PPORT_VIEW;

// This structure describes a remote-provided section for IPC.
typedef struct
{
	// The size of the remote-provided section.
	size_t ViewSize;
	// The address of the view within the local address space.
	void* ViewBase;
	// The address of the view within the remote address space.
	// From the prespective of the current process, this should only be used to calculate
	// addresses meaningful to the receiver.
	uintptr_t ViewRemoteBase;
}
REMOTE_PORT_VIEW, *PREMOTE_PORT_VIEW;

// -------------end of public declarations-------------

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
