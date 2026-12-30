/***
	The Boron Operating System
	Copyright (C) 2024 iProgramInCpp

Module name:
	ex/servsup.c

Abstract:
	This module defines routines to support the implementation
	of system services.

Author:
	iProgramInCpp - 9 August 2024
***/
#include "exp.h"
#include <ps.h>
#include <io.h>

#define MAX_STRING_LENGTH (1048575)

BSTATUS ExDuplicateUserString(char** OutNewString, const char* UserString, size_t StringLength)
{
	BSTATUS Status;

	if (StringLength > MAX_STRING_LENGTH)
		return STATUS_INVALID_PARAMETER;

	Status = MmProbeAddress((void*) UserString, StringLength, false, KeGetPreviousMode());
	if (FAILED(Status))
		return Status;

	char* Str = MmAllocatePool(POOL_PAGED, StringLength + 1);
	if (!Str)
		return STATUS_INSUFFICIENT_MEMORY;

	Str[StringLength] = 0;

	Status = MmSafeCopy(Str, UserString, StringLength, KeGetPreviousMode(), false);
	if (FAILED(Status))
	{
		MmFreePool(Str);
		return Status;
	}

	*OutNewString = Str;
	return STATUS_SUCCESS;
}

BSTATUS ExCopySafeObjectAttributes(POBJECT_ATTRIBUTES OutNewAttrs, POBJECT_ATTRIBUTES UserAttrs, bool TrustAttributesRegion)
{
	BSTATUS Status;

	// Copy the entire struct.  Note that any pointers will be invalid to access (since they're potentially
	// provided from userspace), so we will replace them below.

	if (TrustAttributesRegion)
	{
		memcpy(OutNewAttrs, UserAttrs, sizeof(OBJECT_ATTRIBUTES));
	}
	else
	{
		if (FAILED(Status = MmSafeCopy(OutNewAttrs, UserAttrs, sizeof(OBJECT_ATTRIBUTES), KeGetPreviousMode(), false)))
			return Status;
	}

	char* Name = NULL;
	if (OutNewAttrs->ObjectName &&
		OutNewAttrs->ObjectNameLength &&
		FAILED(Status = ExDuplicateUserString(&Name, OutNewAttrs->ObjectName, OutNewAttrs->ObjectNameLength)))
	{
		return Status;
	}

	OutNewAttrs->ObjectName = Name;
	return STATUS_SUCCESS;
}

void ExDisposeCopiedObjectAttributes(POBJECT_ATTRIBUTES Attributes)
{
	if (Attributes->ObjectName)
		MmFreePool((char*)Attributes->ObjectName);

	Attributes->ObjectName = NULL;
	Attributes->ObjectNameLength = 0;
	Attributes->RootDirectory = HANDLE_NONE;
	Attributes->OpenFlags = 0;
}

// Does the same operation as ObReferenceObjectByHandle, except translates
// special handle values to references to the actual object.
//
// (e.g. CURRENT_PROCESS_HANDLE is translated to the current process)
//
// NOTE: ExReferenceObjectByHandle(CURRENT_THREAD_HANDLE) is not defined for threads that weren't created via Ps.
//
// NOTE: ExReferenceObjectByHandle(CURRENT_PROCESS_HANDLE) is defined for the System process.
BSTATUS ExReferenceObjectByHandle(HANDLE Handle, POBJECT_TYPE ExpectedType, void** OutObject)
{
	if (ExpectedType == PsThreadObjectType && Handle == CURRENT_THREAD_HANDLE)
	{
		void* Thrd = KeGetCurrentThread();
		*OutObject = Thrd;
		ObReferenceObjectByPointer(Thrd);
		return STATUS_SUCCESS;
	}

	if (ExpectedType == PsProcessObjectType && Handle == CURRENT_PROCESS_HANDLE)
	{
		void* Proc = PsGetCurrentProcess();
		*OutObject = Proc;
		ObReferenceObjectByPointer(Proc);
		return STATUS_SUCCESS;
	}

	return ObReferenceObjectByHandle(Handle, ExpectedType, OutObject);
}

// Creates an object from a user system service call.  This ensures that code is not duplicated.
BSTATUS ExCreateObjectUserCall(
	PHANDLE OutHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	POBJECT_TYPE ObjectType,
	size_t ObjectBodySize,
	EX_OBJECT_CREATE_METHOD CreateMethod,
	void* CreateContext,
	int PoolFlag,
	bool TrustHandlePointer
)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;
	bool CopyAttrs = KeGetPreviousMode() == MODE_USER;
	int Flags = 0;

	if (!CopyAttrs)
		Flags |= OB_FLAG_KERNEL;

	if (!ObjectAttributes)
	{
		Attributes.ObjectName = NULL;
		Attributes.ObjectNameLength = 0;
		Attributes.RootDirectory = HANDLE_NONE;
		Attributes.OpenFlags = 0;
	}
	else if (CopyAttrs)
	{
		// If the previous mode was user, don't copy directly.  Instead, use
		// a helper function to copy everything into kernel mode.
		Status = ExCopySafeObjectAttributes(&Attributes, ObjectAttributes, false);
		if (FAILED(Status))
			return Status;
	}
	else
	{
		Attributes = *ObjectAttributes;
	}

	if (!Attributes.ObjectNameLength)
		Flags |= OB_FLAG_NO_DIRECTORY;

	if (PoolFlag & POOL_NONPAGED)
		Flags |= OB_FLAG_NONPAGED;

	void* ParentDirectory = NULL;

	// Reference the parent directory.
	if (Attributes.RootDirectory != HANDLE_NONE)
	{
		Status = ObReferenceObjectByHandle(Attributes.RootDirectory, ObDirectoryType, &ParentDirectory);
		if (FAILED(Status))
			goto Fail;
	}

	if ((Attributes.OpenFlags & OB_OPEN_DUPLICATE_ON_FORK) && ObjectType->TypeInfo.Duplicate == NULL)
	{
		DbgPrint(
			"Attempting to create a duplicate-on-fork object but type %s doesn't support Duplicate.",
			ObjectType->TypeName
		);
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Fail;
	}

	void* OutObject = NULL;
	Status = ObCreateObject(
		&OutObject,
		ParentDirectory,
		ObjectType,
		Attributes.ObjectName,
		Flags,
		ObjectBodySize
	);

	if (ParentDirectory) {
		ObDereferenceObject(ParentDirectory);
	}

	if (FAILED(Status))
		goto Fail;

	// The object was created, so initialize it.
	Status = CreateMethod(OutObject, CreateContext);
	if (FAILED(Status))
		goto Fail;

	// OK, now insert this object into the handle table.
	HANDLE Handle = HANDLE_NONE;
	Status = ObInsertObject(OutObject, &Handle, Attributes.OpenFlags);

	if (FAILED(Status))
		goto FailUndo;

	// Finally, copy the handle.
	Status = MmSafeCopy(OutHandle, &Handle, sizeof(HANDLE), TrustHandlePointer ? MODE_KERNEL : KeGetPreviousMode(), true);
	if (SUCCEEDED(Status))
	{
		// Yay! The creation went smoothly. Remove the initial reference (we still have
		// one reference from the handle table!) and return a success status.
		ObDereferenceObject(OutObject);
		if (CopyAttrs)
			ExDisposeCopiedObjectAttributes(&Attributes);
		return Status;
	}

	// Nope. We will need to dispose of this object and return an error status.
	// First, close the handle.  The status code is ignored because closing it is sure
	// to succeed, and we want to return the cause of the error, and not a handle table
	// error (if it exists).
	(void) ObClose(Handle);

FailUndo:
	// Unlink the object, if possible.  Note that the status is ignored.  This is because
	// unlinking the object can only fail if it isn't linked to a directory, in which case
	// there's no reference count bias to undo.
	(void) ObUnlinkObject(OutObject);

	// Finally, remove the initial (ObCreateObject given) reference.
	ObDereferenceObject(OutObject);

Fail:
	// We will also need to dereference the parent directory if we referenced one.
	if (ParentDirectory)
		ObDereferenceObject(ParentDirectory);

	if (CopyAttrs)
		ExDisposeCopiedObjectAttributes(&Attributes);

	return Status;
}

// Opens an object from a user system service call.  This ensures that code is not duplicated.
BSTATUS ExOpenObjectUserCallEx(
	PHANDLE OutHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	POBJECT_TYPE ObjectType,
	void* ParseContext,
	bool TrustAttributesRegion
)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;
	bool CopyAttrs = KeGetPreviousMode() == MODE_USER;

	if (!ObjectAttributes)
		return STATUS_INVALID_PARAMETER;

	if (CopyAttrs)
	{
		// If the previous mode was user, don't copy directly.  Instead, use
		// a helper function to copy everything into kernel mode.
		Status = ExCopySafeObjectAttributes(&Attributes, ObjectAttributes, TrustAttributesRegion);
		if (FAILED(Status))
			return Status;
	}
	else
	{
		Attributes = *ObjectAttributes;
	}

	if (KeGetPreviousMode() == MODE_USER)
		Attributes.OpenFlags |= OB_OPEN_USER_MODE;

	if ((Attributes.OpenFlags & OB_OPEN_DUPLICATE_ON_FORK) && ObjectType->TypeInfo.Duplicate == NULL)
	{
		DbgPrint(
			"Attempting to open a duplicate-on-fork object but type %s doesn't support Duplicate.",
			ObjectType->TypeName
		);
		Status = STATUS_UNSUPPORTED_FUNCTION;
		goto Fail;
	}

	KPROCESSOR_MODE OldMode = KeSetAddressMode(MODE_KERNEL);

	HANDLE Handle = HANDLE_NONE;
	Status = ObOpenObjectByName(
		Attributes.ObjectName,
		Attributes.RootDirectory,
		Attributes.OpenFlags,
		ObjectType,
		ParseContext,
		&Handle
	);

	KeSetAddressMode(OldMode);

	if (FAILED(Status))
		goto Fail;

	// Finally, copy the handle.
	Status = MmSafeCopy(OutHandle, &Handle, sizeof(HANDLE), KeGetPreviousMode(), true);
	if (SUCCEEDED(Status))
	{
		// Yay! The creation went smoothly. Return success status.
		if (CopyAttrs)
			ExDisposeCopiedObjectAttributes(&Attributes);
		return Status;
	}

	// Nope. We will need to close this object and return an error status.
	// First, close the handle.  The status code is ignored because closing it is sure
	// to succeed, and we want to return the cause of the error, and not a handle table
	// error (if it exists).
	(void) ObClose(Handle);

Fail:
	if (CopyAttrs)
		ExDisposeCopiedObjectAttributes(&Attributes);

	return Status;
}

BSTATUS ExOpenObjectUserCall(
	PHANDLE OutHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	POBJECT_TYPE ObjectType,
	void* ParseContext
)
{
	return ExOpenObjectUserCallEx(
		OutHandle,
		ObjectAttributes,
		ObjectType,
		ParseContext,
		false // TrustAttributesRegion
	);
}

// Closes a handle to an object.
BSTATUS OSClose(HANDLE Handle)
{
	return ObClose(Handle);
}

// Dummy.
BSTATUS OSDummy()
{
	LogMsg("Dummy system call invoked from %p.", KeGetCurrentThread());
	return 0;
}

//#define SHOW_PID_IN_DEBUG_LOGS

// Prints a string to the debug console.
BSTATUS OSOutputDebugString(const char* String, size_t StringLength)
{
	BSTATUS Status;
	char* Memory;

#ifdef SHOW_PID_IN_DEBUG_LOGS
	const int OFFSET = 2 + 2 * sizeof(uintptr_t);
#else
	const int OFFSET = 0;
#endif
	Memory = MmAllocatePool(POOL_PAGED, StringLength + 1 + OFFSET);
	if (!Memory)
		return STATUS_INSUFFICIENT_MEMORY;

	Memory[StringLength + OFFSET] = 0;
	Status = MmSafeCopy(Memory + OFFSET, String, StringLength, KeGetPreviousMode(), false);
	if (SUCCEEDED(Status))
	{
	#ifdef SHOW_PID_IN_DEBUG_LOGS
		char PidBuffer[36];
		snprintf(PidBuffer, sizeof PidBuffer, "%p:              ", KeGetCurrentProcess());
		memcpy(Memory, PidBuffer, OFFSET);
	#endif
		DbgPrintStringLocked(Memory);
	}

	MmFreePool(Memory);
	return Status;
}

// Copies a handle from a process, to another process (it can be the same one).
BSTATUS OSDuplicateHandle(HANDLE SourceHandle, HANDLE DestinationProcessHandle, PHANDLE OutNewHandle, int OpenFlags)
{
	BSTATUS Status;
	PEPROCESS DestinationProcess;
	void* Object;

	Status = ExReferenceObjectByHandle(DestinationProcessHandle, PsProcessObjectType, (void**) &DestinationProcess);
	if (FAILED(Status))
		goto Fail;

	Status = ExReferenceObjectByHandle(SourceHandle, NULL, &Object);
	if (FAILED(Status))
		goto Fail2;

	HANDLE OutHandle = HANDLE_NONE;
	Status = ObInsertObjectProcess(DestinationProcess, Object, &OutHandle, OpenFlags);
	if (FAILED(Status))
		goto Fail3;

	Status = MmSafeCopy(OutNewHandle, &OutHandle, sizeof(HANDLE), KeGetPreviousMode(), true);

Fail3:
	ObDereferenceObject(Object);
Fail2:
	ObDereferenceObject(DestinationProcess);
Fail:
	return Status;
}
