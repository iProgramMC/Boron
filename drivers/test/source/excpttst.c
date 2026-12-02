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

	LogMsg("Test thread exiting...");
	KeTerminateThread(1);
}

void PerformExceptionTest()
{
	PKTHREAD Thrd = CreateThread(ExceptionTestThread, NULL);
	if (Thrd)
		ObDereferenceObject(Thrd);
}
