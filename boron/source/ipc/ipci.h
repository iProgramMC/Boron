#pragma once

#include <ob.h>
#include <mm.h>
#include <ipc.h>

#define IPC_BOOST_LEVEL 2

extern OBJECT_TYPE_INFO IpcPortObjectTypeInfo;

extern POBJECT_TYPE IpcPortObjectType;

// TODO: don't use a global lock.
extern FAST_MUTEX IpcLock;

PIPC_MESSAGE_ITEM IpcAllocateMessage();

void IpcFreeMessage(PIPC_MESSAGE_ITEM Message);

BSTATUS IpcCopyMessageFromUser(
	PIPC_MESSAGE_ITEM Message,
	PPORT_MESSAGE FromMessage,
	PCLIENT_ID ClientId,
	uint32_t Type
);

BSTATUS IpcCopyMessageToUser(
	PIPC_MESSAGE_ITEM Message,
	PPORT_MESSAGE ToMessage
);

void IpcInitializeMessageQueue(PIPC_MESSAGE_QUEUE MessageQueue);

uint32_t IpcGetNextMessageId();

BSTATUS IpcRequestPort(
	PIPC_PORT Port,
	PPORT_MESSAGE RequestMessage
);

void IpcDeletePort(void* ObjectV);

void IpcClosePort(void* ObjectV, int HandleCount);
