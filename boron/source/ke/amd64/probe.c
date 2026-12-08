/***
	The Boron Operating System
	Copyright (C) 2023 iProgramInCpp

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
	iProgramInCpp - 25 November 2023
***/
#include <mm.h>
#include <ke.h>

// NOTE: On AMD64, we *have* to do this. Accesses to non-canonical addresses return
// a general protection fault, instead of a page fault. We aren't set up to handle
// probing using those, not that we'd want to anyway.

bool MmIsAddressCanonical(uintptr_t Address)
{
	int64_t AddressSigned = (int64_t) Address;
	int64_t SignExt = AddressSigned >> 47;

	// The logic is that we convert the address to a signed integer which we then
	// shift right by 47 bits, smearing the upper 47 bits with the 63rd bit of the
	// old value. Thus, if the address is canonical, this is either 0xFFFF..FFFF or
	// 0x0000..0000.  If it's anything else, the upper 16 bits of the address don't
	// match the upper 17th, which means the address is non-canonical.

	return (~SignExt == 0) || (SignExt == 0);
}

bool MmIsAddressRangeValidPages(uintptr_t Address, size_t SizePages, KPROCESSOR_MODE AccessMode)
{
	// Prevent the size from overflowing when turning it into a size in bytes.
	uintptr_t Max = 0xFFFFFFFFFFFFFFFF;

	if (SizePages >= Max / PAGE_SIZE)
		return false;

	return MmIsAddressRangeValid(Address, SizePages * PAGE_SIZE, AccessMode);
}

bool MmIsAddressRangeValid(uintptr_t Address, size_t Size, KPROCESSOR_MODE AccessMode)
{
	// Size == 0 is invalid.
	if (Size == 0)
	{
		DbgPrint("MmProbeAddress: Size of buffer is 0");
		return false;
	}

	// Check for overflow.
	uintptr_t AddressEnd = Address + Size;
	if (AddressEnd < Address)
	{
		DbgPrint("MmProbeAddress: AddressEnd %p < Address %p", AddressEnd, Address);
		return false;
	}

	if (AccessMode == MODE_USER && AddressEnd > MM_USER_SPACE_END)
	{
		DbgPrint(
			"MmProbeAddress: AccessMode == MODE_USER, AddressEnd %p, Address %p, Size: %zu, RA:%p",
			AddressEnd,
			Address,
			Size,
			CallerAddress()
		);
		return false;
	}

#define MASK 0xFFFF800000000000
	return (Address & MASK) == (AddressEnd & MASK);
#undef  MASK
}
