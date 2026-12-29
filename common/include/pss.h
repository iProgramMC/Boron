/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	pss.h

Abstract:
	This header file contains the publicly exposed structure
	definitions for Boron's Process Subsystem.

Author:
	iProgramInCpp - 22 April 2025
***/
#pragma once

#ifdef KERNEL
typedef void *POS_CRITICAL_SECTION;
#else
typedef struct _OS_CRITICAL_SECTION *POS_CRITICAL_SECTION;
#endif

// Loader information.  This information will be used by libboron.so
// (or another interpreter) when launching the executable.
//
// NOTE: This relies on the executable being mapped in such a way that
// the file header and program headers are mapped. However, this *is*
// usually the case for dynamically linked binaries.
typedef struct
{
	// Did the interpreter already run?
	// This is used when libboron.so is not the primary interpreter
	// (so that libboron.so's entry point can just exit)
	bool RanInterpreter;

	// Is the main image already mapped?
	bool MappedImage;

	// Information about the mapped image.
	uintptr_t ImageBase;
	void* FileHeader;
	void* ProgramHeaders;
	const char* Interpreter;

	// Information about the old interpreter.
	//
	// When the new interpreter takes over, if OldInterpreterBase is not NULL,
	// it should call OSFreeVirtualMemory with MEM_PARTIAL.
	void* OldInterpreterBase;
	size_t OldInterpreterSize;
}
LOADER_INFORMATION;

typedef struct
{
	HANDLE Handle;
	char* Path;
	bool PathAllocated;
}
OS_CURDIR, *POS_CURDIR;

typedef struct _PEB
{
	struct _PEB *Self;

	// Size to call free with when you need to free the PEB.
	// (I don't know why you would, but the kernel allows you
	// to do it!)
	size_t PebFreeSize;

	// Execution details
	char*  ImageName;
	size_t ImageNameSize;
	char*  CommandLine;
	size_t CommandLineSize;
	char*  Environment;
	size_t EnvironmentSize;

	LOADER_INFORMATION Loader;

	// Standard I/O handles.
	// Note that the initial process launched by libboron.so gets
	// these as zeros.
	union
	{
		HANDLE StandardIO[3];
		struct
		{
			HANDLE StandardInput;
			HANDLE StandardOutput;
			HANDLE StandardError;
		};
	};

	// The process' current directory.
	OS_CURDIR CurrentDirectory;

	// If OSReplaceProcess is used, this can point to a region in memory
	// with additional information. The starting context and its size is
	// specified in a contract between the executable doing the replace-
	// ment, and the executable replacing it.
	//
	// If the starting context is no longer required, then it can be freed
	// using an OSFreeVirtualMemory call.
	void* StartingContext;
	size_t StartingContextSize;

	// Pointer to a lock to protect the PEB structure.
	POS_CRITICAL_SECTION Lock;
}
PEB, *PPEB;

enum
{
	FILE_STANDARD_INPUT,
	FILE_STANDARD_OUTPUT,
	FILE_STANDARD_ERROR
};

typedef struct
{
	uintptr_t ProcessId;
	uintptr_t ThreadId;
}
CLIENT_ID, *PCLIENT_ID;
