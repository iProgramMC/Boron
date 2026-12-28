#pragma once

#include <ob.h>
#include <mm.h>
#include <ipc.h>

#define IPC_BOOST_LEVEL 2

extern OBJECT_TYPE_INFO IpcPortObjectTypeInfo;

extern POBJECT_TYPE IpcPortObjectType;

PIPC_PORT_MESSAGE IpcAllocateMessage();

void IpcFreeMessage(PIPC_PORT_MESSAGE Message);
