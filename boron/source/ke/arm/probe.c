/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	ke/armv6/probe.c

Abstract:
	This module implements the high level routines for address probing.

	Probing a set of addresses checks that they are usable in kernel mode.
	It also brings all of the demand-pages back in to memory. It works by
	attempting to read from / write to the memory. If the memory is not
	accessible, an invalid page fault is raised by hardware. This makes
	probing about as cheap as just copying the raw data.

Author:
	iProgramInCpp - 26 December 2025
***/
#include <mm.h>
#include <ke.h>

bool MmIsAddressRangeValidPages(uintptr_t Address, size_t SizePages, KPROCESSOR_MODE AccessMode)
{
	// Prevent the size from overflowing when turning it into a size in bytes.
	uintptr_t Max = 0xFFFFFFFF;

	if (SizePages >= Max / PAGE_SIZE)
		return false;

	return MmIsAddressRangeValid(Address, SizePages * PAGE_SIZE, AccessMode);
}

bool MmIsAddressRangeValid(uintptr_t Address, size_t Size, KPROCESSOR_MODE AccessMode)
{
	// Size=0 is invalid.
	if (Size == 0) {
		DbgPrint("MmIsAddressRangeValid FAILURE: Size 0");
		return false;
	}

	// Check for overflow.
	uintptr_t AddressEnd = Address + Size;
	if (AddressEnd < Address) {
		DbgPrint("MmIsAddressRangeValid FAILURE: AddressEnd %p < Address %p", AddressEnd, Address);
		return false;
	}

	if (AccessMode == MODE_USER && AddressEnd > MM_USER_SPACE_END) {
		DbgPrint("MmIsAddressRangeValid FAILURE: AccessMode==MODEUSER   AddressEnd %p  Address %p  Size: %zu  RA:%p", AddressEnd, Address, Size, CallerAddress());
		return false;
	}

	return true;
}
