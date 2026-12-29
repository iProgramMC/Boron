/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	portinit.c

Abstract:
	This module implements the local IPC system's initialization
	routines.

Author:
	iProgramInCpp - 13 June 2026
***/
#include "ipci.h"

POBJECT_TYPE IpcPortObjectType;

FAST_MUTEX IpcLock;

BSTATUS IpcCreatePortObjectType()
{
	BSTATUS Status = ObCreateObjectType(
		"Port",
		&IpcPortObjectTypeInfo,
		&IpcPortObjectType
	);

	if (FAILED(Status))
		DbgPrint("Failed to create port object type: %s (%d)", RtlGetStatusString(Status), Status);

	return Status;
}

bool IpcInitSystem()
{
	ExInitializeFastMutex(&IpcLock);

	if (FAILED(IpcCreatePortObjectType()))
		return false;

	return true;
}
