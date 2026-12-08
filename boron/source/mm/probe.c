/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/amd64/probe.c

Abstract:
	This module implements the high level routines for address probing.

	Probing a set of addresses checks that they are usable in kernel mode.
	It also brings all of the demand-pages back in to memory. It works by
	attempting to read from / write to the memory. If the memory is not
	accessible, an invalid page fault is raised by hardware. This makes
	probing extremely cheap.

Author:
	iProgramInCpp - 8 December 2026
***/
#include <mm.h>
#include <ke.h>
#include <string.h>

// This is the front-end for the probing code. The actual probing
// is performed in assembly, because it's impossible to predict what
// kind of stack layout the C version would use. (It could differ
// depending on compiler version, for example.)
BSTATUS MmProbeAddress(void* Address, size_t Length, bool ProbeForWrite, KPROCESSOR_MODE AccessMode)
{
	if (!MmIsAddressRangeValid((uintptr_t)Address, Length, AccessMode))
		return STATUS_INVALID_PARAMETER;

	const uintptr_t MaxPtr     = (uintptr_t) ~0ULL; // 0b1111...1111
	const uintptr_t HalfMaxPtr = MaxPtr >> 1;       // 0b0111...1111
	const uintptr_t MSBPtrSet  = ~HalfMaxPtr;       // 0b1000...0000

	// If the size is bigger than or equal to MAX_ADDRESS>>1
	if (Length > HalfMaxPtr)
		return STATUS_INVALID_PARAMETER;

	uintptr_t AddressLimit = (uintptr_t) Address + Length;

	// If the address and the address limit are in
	// different halves of the address space
	if (((uintptr_t)Address ^ AddressLimit) == MSBPtrSet)
		return STATUS_INVALID_PARAMETER;

	TRY
	{
		volatile uint8_t* Pointer = Address;

		// Note: We only need to probe every page here.
		for (size_t Counter = 0; Counter < Length; Counter += PAGE_SIZE)
		{
			uint8_t Value = *Pointer;
			if (ProbeForWrite) {
				*Pointer = Value;
			}
		}
	}
	CATCH
	{
		return KeGetExceptionStatus();
	}

	return STATUS_SUCCESS;
}

BSTATUS MmSafeCopy(void* Address, const void* Source, size_t Length, KPROCESSOR_MODE AccessMode, bool VerifyDest)
{
	if (VerifyDest)
	{
		if (!MmIsAddressRangeValid((uintptr_t)Address, Length, AccessMode))
			return STATUS_INVALID_PARAMETER;
	}
	else
	{
		if (!MmIsAddressRangeValid((uintptr_t)Source, Length, AccessMode))
			return STATUS_INVALID_PARAMETER;
	}

	TRY
	{
		memcpy(Address, Source, Length);
	}
	CATCH
	{
		return KeGetExceptionStatus();
	}

	return STATUS_SUCCESS;
}
