/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ex/time.c

Abstract:
	This module implements the time synchronization thread.

Author:
	iProgramInCpp - 26 December 2026
***/
#include <ke.h>
#include <ex.h>
#include <ps.h>

NO_RETURN
void ExTimeSyncThread(UNUSED void* Context)
{
	while (true)
	{
		// sleep for 5 minutes ...
		DbgPrint("ExTimeSyncThread: Waiting 5 minutes.");
		OSSleep(5 * 60 * 1000);

		DbgPrint("ExTimeSyncThread: Re-fetching time from RTC.");
		KeSetCurrentTime(C_UPDATE_FROM_RTC_KEY, false);
	}
}

void ExStartTimeSyncThread()
{
	PETHREAD Thread;
	BSTATUS Status = PsCreateSystemThreadFast(
		&Thread,
		ExTimeSyncThread,
		NULL,    // StartContext
		false    // CreateSuspended
	);

	if (FAILED(Status)) {
		KeCrash("Failed to start time sync thread: %s", RtlGetStatusString(Status));
	}

	ObDereferenceObject(Thread);
}
