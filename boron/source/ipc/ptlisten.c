/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ptlisten.c

Abstract:
	TBA

Author:
	iProgramInCpp - 29 December 2026
***/
#include "ipci.h"

BSTATUS OSReplyWaitReceivePort(
	HANDLE PortHandle,
	void** OutPortContext,
	PPORT_MESSAGE InReplyMessage,
	PPORT_MESSAGE OutReceiveMessage,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSListenPort(
	HANDLE PortHandle,
	PPORT_MESSAGE OutConnectionRequest,
	bool AlertableWait,
	int TimeoutMS
)
{
	BSTATUS Status;

	while (true)
	{
		Status = OSReplyWaitReceivePort(
			PortHandle,
			NULL,  // OutPortContext
			NULL,  // InReplyMessage
			OutConnectionRequest,
			AlertableWait,
			TimeoutMS
		);

		if (FAILED(Status)) {
			break;
		}

		PORT_MESSAGE Header;
		Status = MmSafeCopy(&Header, OutConnectionRequest, sizeof(Header), KeGetPreviousMode(), false);
		if (FAILED(Status)) {
			break;
		}

		if (Header.Type == IPC_MSG_CONNECTION_REQUEST) {
			break;
		}
	}

	return Status;
}
