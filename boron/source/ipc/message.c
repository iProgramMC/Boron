#include "ipci.h"

PIPC_MESSAGE_ITEM IpcAllocateMessage()
{
	PIPC_MESSAGE_ITEM Message = MmAllocatePool(POOL_PAGED, sizeof(IPC_MESSAGE_ITEM));
	if (!Message) {
		return NULL;
	}

	InitializeListHead(&Message->Entry);

	Message->PortContext = NULL;
	Message->ReplyToThread = NULL;
	Message->SenderPort = NULL;

	// TBD

	return Message;
}

void IpcFreeMessage(PIPC_MESSAGE_ITEM Message)
{
	// TBD

	if (Message->ReplyToThread) {
		ObDereferenceObject(Message->ReplyToThread);
		Message->ReplyToThread = NULL;
	}

	if (Message->SenderPort) {
		ObDereferenceObject(Message->SenderPort);
		Message->SenderPort = NULL;
	}

	MmFreePool(Message);
}
