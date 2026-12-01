#include <boron.h>
#include <string.h>
#include <rtl/assert.h>
#include "pebteb.h"

// System call versions.  These are used if the specific architecture
// does not support a global "thread pointer" register.
void* OSGetCurrentPebInternal();
void* OSGetCurrentTebInternal();

// TODO: Don't rely on system calls for i386 and arm.

PPEB OSGetCurrentPeb()
{
#ifdef TARGET_AMD64
	PPEB Peb;
	__asm__("mov %%gs:%c1, %0" : "=r" (Peb) : "i" (offsetof(PEB, Self)));
	return Peb;
#else
	return (PPEB) OSGetCurrentPebInternal();
#endif
}

PTEB OSGetCurrentTeb()
{
#ifdef TARGET_AMD64
	PTEB Teb;
	__asm__("mov %%fs:%c1, %0" : "=r" (Teb) : "i" (offsetof(TEB, Self)));
	return Teb;
#else
	return (PTEB) OSGetCurrentTebInternal();
#endif
}

// Aliases for OSGetCurrentTeb / Peb.
PTEB OSDLLGetCurrentTeb()
{
	return (PTEB) OSGetCurrentTeb();
}

PPEB OSDLLGetCurrentPeb()
{
	return (PPEB) OSGetCurrentPeb();
}

PTEB OSDLLCreateTebObject(PPEB Peb)
{
	if (!Peb)
		Peb = OSDLLGetCurrentPeb();

	PTEB Teb = OSAllocate(sizeof(TEB));
	if (!Teb)
		return NULL;

	memset(Teb, 0, sizeof *Teb);

	// Initialize the TEB structure.
	Teb->Peb = Peb;

	return Teb;
}

BSTATUS OSDLLCreateTeb(PPEB Peb)
{
	PTEB Teb = OSDLLCreateTebObject(Peb);
	if (!Teb)
		return STATUS_INSUFFICIENT_MEMORY;

	OSSetCurrentTeb(Teb);
	return STATUS_SUCCESS;
}

void OSDLLInitializePebLock()
{
	PPEB Peb = OSGetCurrentPeb();
	ASSERT(!Peb->Lock);

	Peb->Lock = OSAllocate(sizeof(OS_CRITICAL_SECTION));
	if (!Peb->Lock)
	{
		// TODO: what do we do? Just exit?
		DbgPrint("OSDLL: Cannot allocate PEB lock.");
		OSExitProcess(1);
	}

	BSTATUS Status = OSInitializeCriticalSection(Peb->Lock);
	if (FAILED(Status))
	{
		OSFree(Peb->Lock);
		DbgPrint("OSDLL: Cannot initialize PEB lock: %s", RtlGetStatusString(Status));
		OSExitProcess(1);
	}
}

void OSDLLAcquirePebLock()
{
	POS_CRITICAL_SECTION PebLock = OSGetCurrentPeb()->Lock;
	if (PebLock) {
		OSEnterCriticalSection(PebLock);
	}
}

void OSDLLReleasePebLock()
{
	POS_CRITICAL_SECTION PebLock = OSGetCurrentPeb()->Lock;
	if (PebLock) {
		OSLeaveCriticalSection(PebLock);
	}
}
