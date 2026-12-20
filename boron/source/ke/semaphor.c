/***
	The Boron Operating System
	Copyright (C) 2023 iProgramInCpp

Module name:
	ke/semaphor.c

Abstract:
	This module implements the kernel semaphore dispatcher
	object. It provides initialize, read state, and release
	functions.

	N.B. Acquiring a semaphore is done by performing a wait
	operation on it.

Author:
	iProgramInCpp - 18 November 2023
***/
#include "ki.h"

void KiReleaseSemaphore(PKSEMAPHORE Semaphore, int Adjustment, KPRIORITY Increment)
{
	ASSERT(Adjustment > 0);
	KiAssertOwnDispatcherLock();

	// Increment the signaled state (permit count) of the object.
	Semaphore->Header.Signaled += Adjustment;

	// Signal the object if needed - maybe we'll wake something up.
	if (Semaphore->Header.Signaled > 0) {
		KiWaitTest(&Semaphore->Header, Increment);
	}
}

// -------- Exposed API --------

void KeInitializeSemaphore(PKSEMAPHORE Semaphore, int PermitCount)
{
	KeInitializeDispatchHeader(&Semaphore->Header, DISPATCH_SEMAPHORE);

	Semaphore->Header.Signaled = PermitCount;
}

int KeReadStateSemaphore(PKSEMAPHORE Semaphore)
{
	ASSERT_SEMAPHORE(Semaphore);

	return AtLoad(Semaphore->Header.Signaled);
}

void KeReleaseSemaphore(PKSEMAPHORE Semaphore, int Adjustment, KPRIORITY Increment)
{
	ASSERT_SEMAPHORE(Semaphore);
	KIPL Ipl = KiLockDispatcher();
	KiReleaseSemaphore(Semaphore, Adjustment, Increment);
	KiUnlockDispatcher(Ipl);
}

void KeReleaseSemaphoreWait(PKSEMAPHORE Semaphore, int Adjustment, KPRIORITY Increment)
{
	ASSERT_SEMAPHORE(Semaphore);
	KiLockDispatcherWait();
	KiReleaseSemaphore(Semaphore, Adjustment, Increment);
}
