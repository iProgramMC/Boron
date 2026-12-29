#pragma once

#include <ob.h>
#include <mm.h>
#include <ipc.h>

#define IPC_BOOST_LEVEL 2

extern OBJECT_TYPE_INFO IpcPortObjectTypeInfo;

extern POBJECT_TYPE IpcPortObjectType;

// Global lock used for inter-port synchronization.
// TODO: Don't share a global lock.
extern FAST_MUTEX IpcLock;

PIPC_PORT_MESSAGE IpcAllocateMessage();

void IpcFreeMessage(PIPC_PORT_MESSAGE Message);

void IpcPushMessage(PIPC_PORT_MESSAGE Message, PIPC_PORT_MESSAGE_QUEUE MessageQueue);

BSTATUS IpcPopMessage(
	PIPC_PORT_MESSAGE_QUEUE MessageQueue,
	PIPC_PORT_MESSAGE* OutMessage,
	bool Alertable,
	int TimeoutMS
);

// NOTE: Nothing to do with the I/O message queue.  Maybe I should rename that one.
void IpcInitializeMessageQueue(PIPC_PORT_MESSAGE_QUEUE MessageQueue);

void IpcDeletePortObject(void* PortObjectV);

void IpcClosePortObject(void* PortObjectV, int HandleCount);
