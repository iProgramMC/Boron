/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	ipcs.h

Abstract:
	This header file contains the publicly exposed structure
	definitions for Boron's IPC Subsystem.

Author:
	iProgramInCpp - 30 December 2026
***/
#pragma once

#include "handle.h"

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
	IPC_MSG_PORT_CLOSED,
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
