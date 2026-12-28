/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/exceptn.h

Abstract:
	This header file contains the implementation details of the
	Safe Exception Handling system within Boron's kernel.

Author:
	iProgramInCpp - 1 December 2026
***/
#pragma once

#include "autorel.h"

// This corresponds to the demand from GCC/Clang that the context frame for
// __builtin_setjmp and __builtin_longjmp contain 5 entries.
typedef void* KRESUME_FRAME[5];

#define SETJMP(ResumeFrame)  __builtin_setjmp(ResumeFrame)
#define LONGJMP(ResumeFrame) __builtin_longjmp(ResumeFrame, 1)

typedef struct
{
	KRESUME_FRAME ResumeFrame;
	LIST_ENTRY ListEntry;
	KIPL Ipl;
	KAUTORELEASE_POOL AutoreleasePool;
#ifdef DEBUG
	int AutoreleasePoolDepth;
	const char* FileName;
	int LineNumber;
#endif
}
KEXCEPTION_CONTEXT, *PKEXCEPTION_CONTEXT;

enum {
	ACCESS_VIOLATION_WRITE = 1,
	ACCESS_VIOLATION_EXECUTE = 2,
	ACCESS_VIOLATION_USER = 4,
};

// TODO: Separate access violations and in-page errors.
typedef struct
{
	// The address of the instruction that caused the access violation.
	uintptr_t FaultPC;
	// The address that was accessed to cause the access violation, if available.
	uintptr_t FaultAddress;
	// The reason the access violation exception was triggered. Some examples:
	// - STATUS_ACCESS_VIOLATION: The memory region is unmapped.
	// - STATUS_HARDWARE_IO_ERROR: A hardware I/O error was reported while performing the in-page
	//   process.
	// - STATUS_INSUFFICIENT_MEMORY: A lazy commit region couldn't be provided with a memory page.
	BSTATUS FaultReason;
	// Mode of failure.  See the above enum.
	uintptr_t FaultMode;
}
ACCESS_VIOLATION_PARAMETERS, *PACCESS_VIOLATION_PARAMETERS;

//
// The implementation of the TRY statement.
//
// Note:
// - KeAddExceptionContext adds the current exception context to the exception stack
//   of the current thread. It always returns non-zero.
// - KeFinishExceptionContext finishes the exception context.  Called at the end of the
//   try block if its execution succeeded, or
//
// First run:
// - sets up the exception context's resume frame.  SETJMP returns zero.
// - adds the exception context to the list. KeAddExceptionContext returns 1.
// - DOES NOT execute KeFinishExceptionContext due to boolean shortcircuiting.
// - executes the attempted code.
// - if it succeeded, goes directly to TRY_END, and calls KeFinishExceptionContext.
//
// Second run (if the first run called KeThrow):
// - SETJMP returns 1, so shortcircuiting prevents KeAddExceptionContext from running.
// - Then the CATCH branches execute.
//
// PROGRAMMING NOTE: Uncaught exceptions are ignored, not forwarded or sent to crash.
// This isn't FULLY intentional, but I'm still thinking of a better solution.
// Try-catch statements MUST end with OR_RETHROW unless it's impossible for exceptions
// to be thrown, other than the expected ones.
//
// PROGRAMMING NOTE: **You may not return from a try block.** You may do so from a
// catch block, but not from a try block.
//
#define __KE_CAT_IMPL(a, b) a ## b
#define __KE_CAT(a, b) __KE_CAT_IMPL(a, b)
#define TRYL(Line, Arc)                                              \
	KEXCEPTION_CONTEXT __KE_CAT(__KiExceptionContext, Line);         \
	KAUTORELEASE_ITEM __KE_CAT(__KiAutoreleaseItems, Line)[Arc];     \
	if (!SETJMP(__KE_CAT(__KiExceptionContext, Line).ResumeFrame) && \
		KeAddExceptionContext(                                       \
			&__KE_CAT(__KiExceptionContext, Line),                   \
			__KE_CAT(__KiAutoreleaseItems, Line),                    \
			Arc                                                      \
		))                                                           \
	{
#define TRY TRYL(__LINE__, 1)

#define TRY_AR(Count) TRYL(__LINE__, Count)

#define TRY_END()                        \
		KeFinishExceptionContext(false); \
	}

//
// The implementation of the CATCH_STATUS statement.  It checks if the exception
// thrown is of a particular type.
//
#define CATCH_STATUS(StatusCode)                                    \
	TRY_END()                                                       \
	else if (KeGetCurrentThread()->ExceptionStatus == (StatusCode))

//
// The CATCH statement, which represents a catch-all block.
//
#define CATCH \
	TRY_END() \
	else

//
// The CATCH_ACCESS_FAULT_IN_RANGE statement, which represents a catch block that takes in
// access fault for a range of addresses and ignores the rest.
//
#define CATCH_ACCESS_FAULT_IN_RANGE(Start, End)                                     \
	TRY_END()                                                                       \
	else if (KeGetCurrentThread()->ExceptionStatus == STATUS_ACCESS_VIOLATION &&    \
			KeGetAccessViolationParameters()->FaultAddress >= (uintptr_t)(Start) && \
			KeGetAccessViolationParameters()->FaultAddress < (uintptr_t)(End))

//
// OR_CATCH_STATUS allows for the chaining of multiple CATCH_CODE statements.
//
#define OR_CATCH_STATUS(StatusCode) \
	else if (KeGetCurrentThread()->ExceptionStatus == (StatusCode))

//
// OR_CATCH allows for the addition of a CATCH statement after a CATCH_CODE
// statement, or a chain of CATCH_STATUS / OR_CATCH_STATUS statements.
//
#define OR_CATCH else

//
// OR_RETHROW allows for the rethrowing of exceptions that haven't been handled.
//
#ifdef DEBUG
#define OR_RETHROW else { \
	KeRethrowDebug(__FILE__, __LINE__); \
}
#else
#define OR_RETHROW else { \
	KeRethrow(); \
}
#endif

//
// KeGetExceptionStatus() allows for the fetching of the current exception code.
//
#define KeGetExceptionStatus() KeGetCurrentThread()->ExceptionStatus

//
// KeGetExceptionParameters() allows for the fetching of the current exception parameters.
//
#define KeGetExceptionParameters() KeGetCurrentThread()->ExceptionParameters

//
// KeGetAccessViolationParameters() allows for the fetching of the current
// access violation exception parameters.
//
#define KeGetAccessViolationParameters() (&KeGetCurrentThread()->AccessViolationParameters)

//
// Throws an exception and returns to the site of the last try/catch block.
//
NO_RETURN
void KeThrow(BSTATUS Status);

//
// Re-throws a previous exception.
//
#ifdef DEBUG
NO_RETURN
void KeRethrowDebug(const char* SourceFileName, int SourceLineNumber);
#else
NO_RETURN
void KeRethrow();
#endif

//
// Throws an exception with additional parameters, and returns to the site
// of the last try/catch block.
//
NO_RETURN
void KeThrowWithParameters(BSTATUS Status, int ParameterCount, ...);

//
// Checks if the exception stack has any items.
//
bool KeIsAnyoneHandlingExceptions();

//
// Internal functions used to aid in the implementation of safe
// exception handling.
//

//
// Finishes the top-most exception context and auto-releases everything
// inside.  If OptionalContext is passed, it is only checked against the
// top of the exception stack in debug mode. Returns the exception context
// slot that was finished.
//
PKEXCEPTION_CONTEXT KeFinishExceptionContext(bool Failure);

#ifdef DEBUG

//
// See KeAddExceptionContext. Always returns 1.
//
int KeAddExceptionContextDebug(
	PKEXCEPTION_CONTEXT ExceptionContext,
	PKAUTORELEASE_ITEM AutoreleaseItems,
	int AutoreleaseCapacity,
	const char* FileName,
	int LineNumber
);

#define KeAddExceptionContext(Context, AutoreleaseItems, AutoreleaseCapacity) \
	KeAddExceptionContextDebug(Context, AutoreleaseItems, AutoreleaseCapacity, __FILE__, __LINE__)

#else

//
// Adds an exception handling context to the exception context stack.
// Always returns 1.
//
int KeAddExceptionContext(
	PKEXCEPTION_CONTEXT ExceptionContext,
	PKAUTORELEASE_ITEM AutoreleaseItems,
	int AutoreleaseCapacity
);

#endif
