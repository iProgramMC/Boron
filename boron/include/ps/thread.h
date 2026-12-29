/***
	The Boron Operating System
	Copyright (C) 2023 iProgramInCpp

Module name:
	ps/thread.h

Abstract:
	This header file defines the ETHREAD structure, which is an
	extension of KTHREAD, and is exposed by the object manager.

Author:
	iProgramInCpp - 26 November 2023
***/
#pragma once

#include <ke/thread.h>

typedef struct tagIPC_MESSAGE_ITEM IPC_MESSAGE_ITEM, *PIPC_MESSAGE_ITEM;

typedef struct ETHREAD_tag
{
	KTHREAD Tcb;

	PEPROCESS Process;

	void* UserStack;

	size_t UserStackSize;

	bool Initialized;

	uint32_t ThreadId;

	// LPC stuff
	LIST_ENTRY ReplyChainEntry;
	PIPC_MESSAGE_ITEM ReplyMessage;
	uint32_t ReplyMessageId;
	KSEMAPHORE ReplySemaphore;
	bool IpcOnThreadExitCalled;
	bool IsReceivedMessageIdValid;
	uint32_t ReceivedMessageId;
}
ETHREAD, *PETHREAD;

#define PsGetCurrentThread() ((PETHREAD) KeGetCurrentThread())

BSTATUS PsCreateSystemThreadFast(
	PETHREAD* OutThread,
	PKTHREAD_START StartRoutine,
	void* StartContext,
	bool CreateSuspended
);

BSTATUS PsCreateSystemThread(
	PHANDLE OutHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	HANDLE ProcessHandle,
	PKTHREAD_START StartRoutine,
	void* StartContext,
	bool CreateSuspended
);

BSTATUS OSCreateThread(
	PHANDLE OutHandle,
	HANDLE ProcessHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PKTHREAD_START ThreadStart,
	void* ThreadContext,
	bool CreateSuspended
);

BSTATUS OSTerminateThread(HANDLE Handle);

BSTATUS OSSetSuspendedThread(HANDLE Handle, bool IsSuspended);

BSTATUS OSSleep(int Milliseconds);

CLIENT_ID PsGetThreadClientId(PETHREAD Thread);

CLIENT_ID PsGetCurrentThreadClientId();

// TODO: Need I do anything more?
#define PsTerminateThread() KeTerminateThread(1)
