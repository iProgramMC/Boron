/***
	The Boron Operating System
	Copyright (C) 2023 iProgramInCpp

Module name:
	ke/except.c

Abstract:
	This module implements the kernel side exception
	handlers.

Author:
	iProgramInCpp - 13 October 2023
***/

#include "ki.h"
#include <mm.h>

#ifdef TARGET_ARM

// Since ARM uses separate exception stacks, we MUST either return where we came,
// or crash inside the exception handler.  This is because we don't (yet) have a
// way to reset the exception stack on ARM to its prior state, other than returning.
#define MUST_RETURN_FROM_HANDLER

#endif

#if defined TARGET_AMD64

#define KI_EXCEPTION_HANDLER_INIT() \
	UNUSED uint64_t FaultPC = TrapFrame->rip;      \
	UNUSED uint64_t FaultAddress = TrapFrame->cr2; \
	UNUSED uint64_t FaultMode    = TrapFrame->ErrorCode; \
	UNUSED int Vector = (int)TrapFrame->IntNumber

#define KI_EXCEPTION_HANDLER_INIT_PAGE_FAULT() KI_EXCEPTION_HANDLER_INIT()

#elif defined TARGET_I386

#define KI_EXCEPTION_HANDLER_INIT() \
	UNUSED uint32_t FaultPC = TrapFrame->Eip;      \
	UNUSED uint32_t FaultAddress = TrapFrame->Cr2; \
	UNUSED uint64_t FaultMode    = TrapFrame->ErrorCode; \
	UNUSED int Vector = TrapFrame->IntNumber

#define KI_EXCEPTION_HANDLER_INIT_PAGE_FAULT() KI_EXCEPTION_HANDLER_INIT()

#elif defined TARGET_ARM

// TODO: an actual vector number
#define KI_EXCEPTION_HANDLER_INIT() \
	UNUSED uint32_t FaultPC = TrapFrame->Lr; \
	UNUSED uint32_t Vector = 0;

#define KI_EXCEPTION_HANDLER_INIT_PAGE_FAULT() \
	UNUSED uint32_t FaultPC = TrapFrame->Lr; \
	UNUSED uint32_t FaultAddress, FaultMode; \
	UNUSED uint32_t Vector = 0; \
	if (KiHandlingInstructionFault()) { \
		FaultAddress = KiReadIfar(); \
		FaultMode = KiReadIfsr() & 0xFFFF; \
		FaultMode |= MM_FAULT_INSNFETCH; \
	} else { \
		FaultAddress = KiReadDfar(); \
		FaultMode = KiReadDfsr() & 0xFFFF; \
	} \
	if (FaultPC < MM_USER_SPACE_END) { \
		FaultMode |= MM_FAULT_USER; \
	}

#else

#error Go implement KI_EXCEPTION_HANDLER_INIT!

#endif

#ifdef MUST_RETURN_FROM_HANDLER

static void KePrepareThrow(PKREGISTERS TrapFrame, BSTATUS Status)
{
#ifdef TARGET_ARM
	TrapFrame->Lr = (uint32_t) &KeThrow;
	TrapFrame->R0 = (uint32_t) Status;
#else
	#error Please define the return mechanism.
#endif
}

#endif

void KeOnUnknownInterrupt(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT();

#if defined TARGET_AMD64 || defined TARGET_I386
#define SPECIFIER "0x%02x"
#else
#define SPECIFIER "0x%08x"
#endif
	DbgPrint("** Unknown interrupt " SPECIFIER " at %p on CPU %u", Vector, FaultPC, KeGetCurrentPRCB()->LapicId);
	KeCrash("Unknown interrupt " SPECIFIER " at %p on CPU %u", Vector, FaultPC, KeGetCurrentPRCB()->LapicId);
#undef SPECIFIER
}

void KeOnDoubleFault(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT();

#ifdef MUST_RETURN_FROM_HANDLER
	KePrepareThrow(TrapFrame, STATUS_MULTIPLE_EXCEPTIONS);
#else
	KeThrowWithParameters(STATUS_MULTIPLE_EXCEPTIONS, 1, FaultPC);
#endif
}

void KeOnProtectionFault(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT();

#ifdef MUST_RETURN_FROM_HANDLER
	KePrepareThrow(TrapFrame, STATUS_ACCESS_VIOLATION);
#else

	// TODO: Decode the instruction at FaultPC rather than just throwing...
	KeThrowWithParameters(
		STATUS_ACCESS_VIOLATION,
		4, // ParameterCount
		FaultPC,
		(uintptr_t) 0xFFFFFFFFFFFFFFFF, // Unspecified address
		STATUS_PROTECTION_FAULT,        // Fault reason
		0                               // Unspecified access violation mode
	);
#endif
}

void KeOnUndefinedInstruction(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT();

#ifdef MUST_RETURN_FROM_HANDLER
	KePrepareThrow(TrapFrame, STATUS_INVALID_INSTRUCTION);
#else
	KeThrowWithParameters(STATUS_INVALID_INSTRUCTION, 1, FaultPC);
#endif
}

void KeOnIntegerDivisionByZero(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT();

#ifdef MUST_RETURN_FROM_HANDLER
	KePrepareThrow(TrapFrame, STATUS_INTEGER_DIVISION_BY_ZERO);
#else
	KeThrowWithParameters(STATUS_INTEGER_DIVISION_BY_ZERO, 1, FaultPC);
#endif
}

extern void MmProbeAddressSubEarlyReturn();

static int KeConvertHardwareFaultMode(int FaultMode)
{
	int Mode = 0;
	if (FaultMode & MM_FAULT_WRITE) {
		Mode |= ACCESS_VIOLATION_WRITE;
	}
	if (FaultMode & MM_FAULT_USER) {
		Mode |= ACCESS_VIOLATION_USER;
	}
	if (FaultMode & MM_FAULT_INSNFETCH) {
		Mode |= ACCESS_VIOLATION_EXECUTE;
	}
	return Mode;
}

void KeOnPageFault(PKREGISTERS TrapFrame)
{
	KI_EXCEPTION_HANDLER_INIT_PAGE_FAULT();

#ifdef DEBUG2
	DbgPrint("handling fault ip=%p, faultaddr=%p, faultmode=%p", FaultPC, FaultAddress, FaultMode);
#endif

	BSTATUS FaultReason = STATUS_SUCCESS;
	PKTHREAD Thread = KeGetCurrentThread();

	if (FaultPC <= MM_USER_SPACE_END && FaultAddress > MM_USER_SPACE_END)
		FaultReason = STATUS_ACCESS_VIOLATION;

	if (KeGetIPL() >= IPL_DPC)
	{
		// Page faults may only be taken at IPL_APC or lower.  This is to prevent
		// deadlock and synchronization issues.  Don't handle the page fault, but
		// instead, immediately return the specific status.
		FaultReason = STATUS_IPL_TOO_HIGH;
	}
	else if (Thread)
	{
		// If there are any other immediately observable bad accesses, handle them here.
		// For example, perhaps we might force the first page (0-0xFFF) to always be
		// invalid, so this condition may be added here.

		if (SUCCEEDED(FaultReason))
		{
			do
			{
				FaultReason = MmPageFault(FaultPC, FaultAddress, FaultMode);
			}
			while (FaultReason == STATUS_REFAULT);
		}

		if (SUCCEEDED(FaultReason))
		{
			KeInvalidatePage((void*) FaultAddress);
			return;
		}

		/*
		// Invalid page fault!
		if (KeGetPreviousMode() == MODE_USER)
		{
			// TODO: Send a segmentation fault signal?
			// TODO: Kill this thread immediately?
		}
		*/
	}

#ifdef MUST_RETURN_FROM_HANDLER

	// TODO: DO NOT lose these.
	DbgPrint("About to throw access violation exception.");
	DbgPrint("Here are the details, because we're about to lose them. (for now)");
	DbgPrint("Fault reason: %d - %s", FaultReason, RtlGetStatusString(FaultReason));
	DbgPrint("Fault PC: %p", FaultPC);
	DbgPrint("FaultAddress: %p", FaultAddress);
	DbgPrint("FaultMode: %d", KeConvertHardwareFaultMode(FaultMode));

	KePrepareThrow(TrapFrame, STATUS_ACCESS_VIOLATION);

#else

	KeThrowWithParameters(
		STATUS_ACCESS_VIOLATION,
		4, // ParameterCount
		FaultPC,
		FaultAddress,
		FaultReason,
		KeConvertHardwareFaultMode(FaultMode)
	);

#endif
}
