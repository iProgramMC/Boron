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
#include <string.h>

#ifdef KeAddExceptionContext
#undef KeAddExceptionContext
#endif

int KeAddExceptionContext(
	PKEXCEPTION_CONTEXT ExceptionContext,
	PKAUTORELEASE_ITEM AutoreleaseItems,
	int AutoreleaseCapacity
)
{
	PKTHREAD Thread = KeGetCurrentThread();

	InsertHeadList(&Thread->ExceptionContextStack, &ExceptionContext->ListEntry);

	// Save other information about the thread that we'll want to restore.
	ExceptionContext->Ipl = KeGetIPL();

#ifdef DEBUG
	ExceptionContext->AutoreleasePoolDepth = Thread->AutoreleasePoolDepth;
#endif

	ExceptionContext->AutoreleasePool.Items = AutoreleaseItems;
	ExceptionContext->AutoreleasePool.ItemCount = 0;
	ExceptionContext->AutoreleasePool.Capacity = AutoreleaseCapacity;

	// Begin the autorelease pool associated with this exception context.
	KeStartAutoreleasePool(&ExceptionContext->AutoreleasePool);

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

#ifdef DEBUG
	if ((uintptr_t) ExceptionContext->ListEntry.Flink < MM_KERNEL_SPACE_BASE ||
		(uintptr_t) ExceptionContext->ListEntry.Blink < MM_KERNEL_SPACE_BASE)
	{
		KeCrash(
			"Corrupted exception context (%p, %p)",
			ExceptionContext->ListEntry.Flink,
			ExceptionContext->ListEntry.Blink
		);
	}

	if (ExceptionContext->Ipl < 0 || ExceptionContext->Ipl > IPL_DPC)
	{
		KeCrash(
			"Exceptions may not be used at IPL %d (corrupted state?)",
			ExceptionContext->Ipl
		);
	}
#endif

	RemoveEntryList(&ExceptionContext->ListEntry);

	KeEndAutoreleasePool(&ExceptionContext->AutoreleasePool);
	ASSERT(ExceptionContext->AutoreleasePoolDepth == Thread->AutoreleasePoolDepth);

	if (Failure) {
		KeLowerIPL(ExceptionContext->Ipl);
	}
	else if (KeGetIPL() != ExceptionContext->Ipl) {
		KeCrash("IPL not lowered to previous level when exiting an exception handling context");
	}

	return ExceptionContext;
}

NO_RETURN
void KeThrow(BSTATUS Status)
{
	PKTHREAD Thread = KeGetCurrentThread();
	Thread->ExceptionStatus = Status;

	PKEXCEPTION_CONTEXT Context = KeFinishExceptionContext(true);
	LONGJMP(Context->ResumeFrame);
}

NO_RETURN
void KeThrowWithMessage(BSTATUS Status, const char* Format, ...)
{
	PKTHREAD Thread = KeGetCurrentThread();

#ifdef DEBUG
	char Buffer[512];
	if (Format && Thread->ExceptionContextStack.Flink == &Thread->ExceptionContextStack)
	{
		va_list List;
		va_start(List, Format);
		vsnprintf(Buffer, sizeof Buffer, Format, List);
		va_end(List);
		Buffer[sizeof Buffer - 1] = 0;

		KeCrash(
			"Uncaught kernel mode exception %08x (%s)\nMessage: %s",
			Thread->ExceptionStatus,
			RtlGetStatusString(Thread->ExceptionStatus),
			Buffer
		);
	}
#else
	// Format is unused here.
	(void) Format;
#endif

	Thread->ExceptionStatus = Status;

	PKEXCEPTION_CONTEXT Context = KeFinishExceptionContext(true);
	LONGJMP(Context->ResumeFrame);
}

bool KeIsAnyoneHandlingExceptions()
{
	PKTHREAD Thread = KeGetCurrentThread();
	return !IsListEmpty(&Thread->ExceptionContextStack);
}

#ifdef DEBUG

int KeAddExceptionContextDebug(
	PKEXCEPTION_CONTEXT ExceptionContext,
	PKAUTORELEASE_ITEM AutoreleaseItems,
	int AutoreleaseCapacity,
	const char* FileName,
	int LineNumber
)
{
	ExceptionContext->FileName = FileName;
	ExceptionContext->LineNumber = LineNumber;
	return KeAddExceptionContext(
		ExceptionContext,
		AutoreleaseItems,
		AutoreleaseCapacity
	);
}

#endif
