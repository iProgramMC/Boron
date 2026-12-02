/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/exceptn.c

Abstract:
	This module implements safe exception handling mechanisms
	within Boron.

Author:
	iProgramInCpp - 2 December 2026
***/
#include <ke.h>

#ifdef KeAddExceptionContext
#undef KeAddExceptionContext
#endif

int KeAddExceptionContext(PKEXCEPTION_CONTEXT ExceptionContext)
{
	PKTHREAD Thread = KeGetCurrentThread();

	InsertHeadList(&Thread->ExceptionContextStack, &ExceptionContext->ListEntry);

	// Save other information about the thread that we'll want to restore.
	ExceptionContext->Ipl = KeGetIPL();

#ifdef DEBUG
	ExceptionContext->AutoreleasePoolDepth = Thread->AutoreleasePoolDepth;
#endif

	// Begin the autorelease pool associated with this exception context.
	KeStartAutoreleasePool();

	return 1;
}

PKEXCEPTION_CONTEXT KeFinishExceptionContext(bool Failure)
{
	PKTHREAD Thread = KeGetCurrentThread();

	if (Thread->ExceptionContextStack.Flink == &Thread->ExceptionContextStack)
	{
		KeCrash(
			"Uncaught kernel mode exception %08x (%s)",
			Thread->ExceptionStatus,
			RtlGetStatusString(Thread->ExceptionStatus)
		);
	}

	PKEXCEPTION_CONTEXT ExceptionContext = CONTAINING_RECORD(
		Thread->ExceptionContextStack.Flink,
		KEXCEPTION_CONTEXT,
		ListEntry
	);

	RemoveEntryList(&ExceptionContext->ListEntry);

	KeEndAutoreleasePool();
	ASSERT(ExceptionContext->AutoreleasePoolDepth == Thread->AutoreleasePoolDepth);

	if (Failure) {
		KeLowerIPL(ExceptionContext->Ipl);
	}
	else if (KeGetIPL() != ExceptionContext->Ipl) {
		KeCrash("IPL not lowered to previous level when exiting an exception handling context");
	}

	return 0;
}

NO_RETURN
void KeThrow(BSTATUS Status)
{
	PKTHREAD Thread = KeGetCurrentThread();
	Thread->ExceptionStatus = Status;

	PKEXCEPTION_CONTEXT Context = KeFinishExceptionContext(true);
	LONGJMP(Context->ResumeFrame);
}

#ifdef DEBUG

int KeAddExceptionContextDebug(
	PKEXCEPTION_CONTEXT ExceptionContext,
	const char* FileName,
	int LineNumber
)
{
	ExceptionContext->FileName = FileName;
	ExceptionContext->LineNumber = LineNumber;
	return KeAddExceptionContext(ExceptionContext);
}

#endif
