/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ipc.h

Abstract:
	This header file contains declarations for the Boron local
	interprocess communication (IPC) port object and its interfaces.

Author:
	iProgramInCpp - 28 December 2026
***/
#pragma once

#include <ke.h>
#include <mm.h>
#include <ps.h>

// TODO: make these public.
// -------------beginning of public declarations-------------

// Note: Also includes sizeof(PORT_MESSAGE).
#define PORT_MAX_MESSAGE_LENGTH_TOTAL (256)

#define PORT_MAX_MESSAGE_LENGTH_DATA \
	(PORT_MAX_MESSAGE_LENGTH_TOTAL \
		- sizeof(PORT_MESSAGE) - sizeof(PORT_MESSAGE_OPAQUE))

enum
{
	PORT_SERVER_CONNECTION,
	PORT_UNCONNECTED_COMMUNICATION,
	PORT_SERVER_COMMUNICATION,
	PORT_CLIENT_COMMUNICATION,
};

enum
{
	// Request expecting a reply.
	IPC_MSG_REQUEST,
	// Reply to an IPC_MSG_REQUEST message.
	IPC_MSG_REPLY,
	// Request that doesn't expect a reply.
	IPC_MSG_DATAGRAM,
	// Reply to an IPC_MSG_REPLY, received asynchronously, because
	// the thread wasn't waiting for a reply.
	IPC_MSG_ASYNC_REPLY,
	// Indicates that the client disconnected nicely.
	IPC_MSG_PORT_CLOSED,
	// Indicates that the client was terminated unwillingly.
	IPC_MSG_UNCLEAN_CLOSE,
	// Indicates a connection request.
	IPC_MSG_CONNECTION_REQUEST,
};

// If the port doesn't have a name associated with it.
#define PORT_FLAGS_NAMELESS (1 << 0)

typedef struct
{
	uint32_t Length;
	uint16_t HeaderLength;
	uint16_t Type;
	CLIENT_ID ClientId;
	uint32_t MessageId;
}
PORT_MESSAGE, *PPORT_MESSAGE;

typedef struct
{
	uintptr_t Opaque[4];
}
PORT_MESSAGE_OPAQUE, *PPORT_MESSAGE_OPAQUE;

typedef struct
{
	PORT_MESSAGE Message;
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

typedef struct tag_IPC_PORT_OBJECT IPC_PORT_OBJECT, *PIPC_PORT_OBJECT;

typedef struct
{
	PORT_VIEW ClientPortView;
	REMOTE_PORT_VIEW ServerPortView;
	PMMSECTION SectionToMap;
	PIPC_PORT_OBJECT ClientPort;
}
IPC_CONNECT_REQUEST_DATA, *PIPC_CONNECT_REQUEST_DATA;

static_assert(
	sizeof(IPC_CONNECTION_MESSAGE_DATA) < PORT_MAX_MESSAGE_LENGTH_DATA,
	"Fix it!"
);

typedef struct
{
	LIST_ENTRY Entry;
	PETHREAD RepliedToThread; // referenced when replying, dereferenced by the reply receiver
	void* PortContext;
	PORT_MESSAGE Header;
	char Data[PORT_MAX_MESSAGE_LENGTH_DATA];
}
IPC_PORT_MESSAGE, *PIPC_PORT_MESSAGE;

static_assert(
	sizeof(PORT_MESSAGE_OPAQUE) + sizeof(PORT_MESSAGE_BUFFER) == sizeof(IPC_PORT_MESSAGE),
	"Well, I calibrated it so that these would be the same size.  Fix it!"
);

typedef struct
{
	FAST_MUTEX Mutex;
	LIST_ENTRY MessageList;
	// TODO: this semaphore should be allocated separately in NP pool.
	// We don't currently perform out-paging on paged pool though.
	KSEMAPHORE Semaphore;
	uint32_t NextMessageId;
}
IPC_PORT_MESSAGE_QUEUE, *PIPC_PORT_MESSAGE_QUEUE;

struct tag_IPC_PORT_OBJECT
{
	int Type;
	uint32_t Flags;
	PIPC_PORT_OBJECT ConnectionPort;
	PIPC_PORT_OBJECT ConnectedPort;
	IPC_PORT_MESSAGE_QUEUE MessageQueue;
	CLIENT_ID CreatorId;
	PETHREAD ClientThread;
	void* CommunicationPortContext;
	void* ClientSectionBase;
	void* ServerSectionBase;
	size_t ClientSectionSize;
	size_t ServerSectionSize;
	PEPROCESS SectionsMappedInProcess;
	size_t MaxMessageLength;
	PMMSECTION SharedSection;
	FAST_MUTEX Mutex;
	LIST_ENTRY ReplyChainHead;
	LIST_ENTRY DataInfoChainHead;
};

#ifdef KERNEL

bool IpcInitSystem();

#endif
