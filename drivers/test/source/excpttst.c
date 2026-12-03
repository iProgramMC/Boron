/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	excpttst.c

Abstract:
	This module performs tests over the autorelease and exception
	handling logic.

Author:
	iProgramInCpp - 2 December 2026
***/
#include <ke.h>
#include <ex.h>
#include <ps.h>
#include "utils.h"

static FAST_MUTEX FastMutex;
static KEVENT Event1, Event2;

NO_RETURN void ExceptionTestThread(UNUSED void* Unused)
{
	OSSleep(100);

	LogMsg("Testing an empty condition!");
	TRY {
		LogMsg("Here's some work that could, but shouldn't, fail.");
	}
	CATCH {
		LogMsg("Caught something!");
	}

	LogMsg("Testing a page fault!");
	TRY {
		volatile int* Pointer = (volatile int*) 0xDEADBEEF;
		*Pointer = 0xDEADBEEF;
		LogMsg("Wrote successfully!?");
	}
	CATCH_STATUS (STATUS_ACCESS_VIOLATION) {
		LogMsg("** Caught an access violation!");
	}
	OR_CATCH {
		LogMsg("** Caught something else!");
	}

	LogMsg("Testing a division by zero.");
	TRY {
		int Stuff = 5;
		volatile int* Pointer;
		Pointer = &Stuff;
		ASM("":::"memory");
		*Pointer = 0;
		ASM("":::"memory");

		int Something = 5 / *Pointer;

		LogMsg("Divided by zero successfully!? (OK on ARM)  Value: %d", Something);
	}
	CATCH_STATUS (STATUS_INTEGER_DIVISION_BY_ZERO) {
		LogMsg("** Caught integer division by zero");
	}
	OR_CATCH {
		LogMsg("** Caught something else!");
	}

	LogMsg("Trying to acquire a mutex, throw an exception and see if it got released.");
	TRY {
		ExAcquireFastMutex(&FastMutex, false);
		ExAutoreleaseFastMutex(&FastMutex);

		OSSleep(100);

		// simulate someone throwing an exception
		KeThrow(STATUS_INTEGER_DIVISION_BY_ZERO);
	}
	CATCH {
		LogMsg("Caught something!");
	}

	KeSetEvent(&Event1, 1);
	LogMsg("Should've released it by now...");

	LogMsg("Trying to acquire a mutex, DON'T throw an exception and see if it got released.");
	TRY {
		ExAcquireFastMutex(&FastMutex, false);
		ExAutoreleaseFastMutex(&FastMutex);
		OSSleep(100);
	}
	CATCH {
		LogMsg("Caught something!");
	}

	KeSetEvent(&Event2, 1);
	LogMsg("Should've released it by now...");

	LogMsg("Test thread exiting...");
	KeTerminateThread(1);
}

void PerformExceptionTest()
{
	ExInitializeFastMutex(&FastMutex);
	KeInitializeEvent(&Event1, EVENT_NOTIFICATION, false);
	KeInitializeEvent(&Event2, EVENT_NOTIFICATION, false);

	PKTHREAD Thrd = CreateThread(ExceptionTestThread, NULL);
	if (Thrd)
		ObDereferenceObject(Thrd);

	LogMsg("Waiting for test to run...");

	KeWaitForSingleObject(&Event1, false, TIMEOUT_INFINITE, MODE_KERNEL);

	ExAcquireFastMutex(&FastMutex, false);
	LogMsg("Acquired fast mutex (1)");
	ExReleaseFastMutex(&FastMutex);


	KeWaitForSingleObject(&Event2, false, TIMEOUT_INFINITE, MODE_KERNEL);

	ExAcquireFastMutex(&FastMutex, false);
	LogMsg("Acquired fast mutex (2)");
	ExReleaseFastMutex(&FastMutex);

}
