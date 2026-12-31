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
#include <ps.h>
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

#ifdef DEBUG
	size_t ProcessId = 0;
	const char* ProcessName = "[unknown]";

	// TODO: Dependency violation.  Ke should not depend on something from Ps.
	// However, this isn't *that* bad because we're about to crash anyway.
	PEPROCESS CurrentProcess = PsGetCurrentProcess();
	if (CurrentProcess)
	{
		ProcessId = CurrentProcess->ProcessId;
		ProcessName = CurrentProcess->ImageName;
	}
#endif

	if (Thread->ExceptionContextStack.Flink == &Thread->ExceptionContextStack)
	{
		if (Thread->ExceptionStatus == STATUS_ACCESS_VIOLATION)
		{
			PACCESS_VIOLATION_PARAMETERS Parameters = &Thread->AccessViolationParameters;
			KeCrash(
				"Uncaught access violation exception\n"
			#ifdef DEBUG
				" * Faulting process: %zu (%s)\n"
			#endif
				" * Program counter:  %p\n"
				" * Accessed address: %p\n"
				" * Fault status:     %d (%s)\n"
				" * Fault type:       %s (%s)",
			#ifdef DEBUG
				ProcessId, ProcessName,
			#endif
				Parameters->FaultPC,
				Parameters->FaultAddress,
				Parameters->FaultReason,
				RtlGetStatusString(Parameters->FaultReason),
				(Parameters->FaultMode & ACCESS_VIOLATION_EXECUTE) ? "Execute" :
				(Parameters->FaultMode & ACCESS_VIOLATION_WRITE) ? "Write" : "Read",
				(Parameters->FaultMode & ACCESS_VIOLATION_USER) ? "User mode" : "Kernel mode"
			);
		}
		else
		{
			uintptr_t* Parameters = Thread->ExceptionParameters;
			KeCrash(
				"Uncaught kernel mode exception %d (%s)\n"
			#ifdef DEBUG
				"Faulting process: %zu (%s)\n"
			#endif
				"Parameters: %p %p %p %p",
				Thread->ExceptionStatus,
				RtlGetStatusString(Thread->ExceptionStatus),
			#ifdef DEBUG
				ProcessId, ProcessName,
			#endif
				Parameters[0],
				Parameters[1],
				Parameters[2],
				Parameters[3]
			);
		}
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
void KeThrowWithParameters(BSTATUS Status, int ParameterCount, ...)
{
	PKTHREAD Thread = KeGetCurrentThread();
	Thread->ExceptionStatus = Status;

	int MaxParameterCount = (int) ARRAY_COUNT(Thread->ExceptionParameters);
	if (ParameterCount > MaxParameterCount)
	{
		DbgPrint(
			"KeThrowWithParameters received %d parameters, can only store %d, so rest were discarded.",
			ParameterCount,
			MaxParameterCount
		);

		ParameterCount = MaxParameterCount;
	}

	// Collect parameters from the call.
	va_list vl;
	va_start(vl, ParameterCount);
	for (int i = 0; i < ParameterCount; i++)
	{
		Thread->ExceptionParameters[i] = va_arg(vl, uintptr_t);
	}
	va_end(vl);

	// Reset the rest of the parameters to zero.
	for (int i = ParameterCount; i < MaxParameterCount; i++)
	{
		Thread->ExceptionParameters[i] = 0;
	}

	PKEXCEPTION_CONTEXT Context = KeFinishExceptionContext(true);
	LONGJMP(Context->ResumeFrame);
}

NO_RETURN
void KeThrow(BSTATUS Status)
{
	PKTHREAD Thread = KeGetCurrentThread();
	Thread->ExceptionStatus = Status;

	int MaxParameterCount = (int) ARRAY_COUNT(Thread->ExceptionParameters);
	for (int i = 0; i < MaxParameterCount; i++)
	{
		Thread->ExceptionParameters[i] = 0;
	}

	PKEXCEPTION_CONTEXT Context = KeFinishExceptionContext(true);
	LONGJMP(Context->ResumeFrame);
}

#ifdef DEBUG
NO_RETURN
void KeRethrowDebug(const char* SourceFileName, int SourceLineNumber)
#else
NO_RETURN
void KeRethrow()
#endif
{
#ifdef DEBUG
	PKTHREAD Thread = KeGetCurrentThread();
	DbgPrint(
		"KeRethrowDebug: %s:%d   Rethrowing exception %d (%s)",
		SourceFileName,
		SourceLineNumber,
		Thread->ExceptionStatus,
		RtlGetStatusString(Thread->ExceptionStatus)
	);
#endif

	// The exception status and parameters are not modified.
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
