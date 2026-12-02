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
typedef uintptr_t KRESUME_FRAME[5];

#define SETJMP(ResumeFrame)  __builtin_setjmp(ResumeFrame)
#define LONGJMP(ResumeFrame) __builtin_longjmp(ResumeFrame, 1)

typedef struct
{
	KRESUME_FRAME ResumeFrame;
	LIST_ENTRY ListEntry;
	KIPL Ipl;
#ifdef DEBUG
	int AutoreleasePoolDepth;
	const char* FileName;
	int LineNumber;
#endif
}
KEXCEPTION_CONTEXT, *PKEXCEPTION_CONTEXT;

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
#define TRY                                                    \
	KEXCEPTION_CONTEXT ExceptionContext_##__LINE__;            \
	if ((!SETJMP(ExceptionContext_##__LINE__.ResumeFrame) &&   \
		KeAddExceptionContext(&ExceptionContext##__LINE__))    \
	{                                                          \

//
// The implementation of the TRY_END statement.
//
#define TRY_END                          \
		KeFinishExceptionContext(false); \
	}

//
// The implementation of the CATCH_STATUS statement.
//
#define CATCH_STATUS(StatusCode)                                    \
	else if (KeGetCurrentThread()->ExceptionStatus == (StatusCode)) \

//
// The implementation of the CATCH statement.
//
#define CATCH \
	else

//
// Throws an exception and returns to the site of the last try/catch block.
//
NO_RETURN
void KeThrow(BSTATUS Status);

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
	const char* FileName,
	int LineNumber
);

#define KeAddExceptionContext(Context) KeAddExceptionContextDebug(Context, __FILE__, __LINE__)

#else

//
// Adds an exception handling context to the exception context stack.
// Always returns 1.
//
int KeAddExceptionContext(PKEXCEPTION_CONTEXT ExceptionContext);

#endif
