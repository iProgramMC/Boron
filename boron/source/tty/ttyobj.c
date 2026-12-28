/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	ttyobj.c

Abstract:
	This module implements the TTY (Virtual Teletype)
	object.

Author:
	iProgramInCpp - 29 October 2025
***/
#include "ttyi.h"

#define TERMINAL_H2S_MQUEUE_FLAGS_COOKED (IO_MQ_TRUNCATE_PARTIAL_READS \
	| IO_MQ_STOP_ON_EMPTY_MESSAGES \
	| IO_MQ_SEGMENT_MESSAGES)

// In raw mode, the host to session pipe is mostly a dumb stream with
// optional conversions.
#define TERMINAL_H2S_MQUEUE_FLAGS_RAW  IO_MQ_STREAM

// The session to host pipe is mostly a dumb stream with optional
// conversions.
#define TERMINAL_S2H_MQUEUE_FLAGS      IO_MQ_STREAM

// 8 KB for that the whole message queue can hold at once.
#define TERMINAL_BYTE_CAPACITY         8192

// This many bytes should be free to start waking up writers.
#define TERMINAL_BYTES_FOR_WAKEUP      256

// A maximum of 1024 messages (write calls) can be stored.
#define TERMINAL_MAX_MESSAGE_COUNT     1024

// 4 KB for the maximum length of a message.
#define TERMINAL_MAX_MESSAGE_LENGTH    4096

//
// The pseudo-terminal subsystem will be implemented using three
// objects:
//
// 1. The pseudoterminal object itself.
//
// It realizes the connection between the host handle (the terminal
// emulator), and the session handle(s) (the applications running
// through that terminal).  I deemed it necessary to create a whole
// new executive object type and object types because this kind of
// support logic is important to implement in the kernel.
//
// It will be an object manager object of type ``Terminal''.  It
// will not be directly writable using OSWriteFile and OSReadFile
// as it is not a file.
//
// 2. The pseudoterminal "host" file.
//
// This is a regular FCB (that file objects reference), which *can*
// be written to using OSWriteFile and OSReadFile.
//
// 3. The pseudoterminal "session" file.
//
// This is another regular FCB (that different file objects take a
// reference to), which is also writable using the OSWriteFile and
// OSReadFile system services, but it will see more traffic than
// the host side file, as several programs may be writing to it at
// once. (for example, if you run many programs with the `&` flag
// to put them in the background.
//
// Terminals can be created using the OSCreateTerminal system call.
// This will give a handle to the terminal object  (which will be
// distinct from the host and session pseudo-files).
//
// Then, handles to both host and session files can be created with
// the OSCreateIOHandlesTerminal system service, and it creates the
// handles for the host and session side (but they can pass null if
// they don't care about one of the handles).  Both handles will be
// read/writable using the OSReadFile/OSWriteFile system service.
//

OBJECT_TYPE_INFO TtyTerminalObjectTypeInfo =
{
	.NonPagedPool = false,
	.MaintainHandleCount = false,
	.Delete = TtyDeleteTerminal,
};

void TtyDeleteTerminal(void* ObjectV)
{
	// NOTE: references to the terminal object are held for every
	// file object
	PTERMINAL Terminal = ObjectV;

	ObDereferenceObject(Terminal->HostToSessionMessageQueue);
	ObDereferenceObject(Terminal->SessionToHostMessageQueue);
	ObDereferenceObject(Terminal->HostToSessionPipe);
	ObDereferenceObject(Terminal->SessionToHostPipe);
	IoFreeFcb(Terminal->HostFcb);
	IoFreeFcb(Terminal->SessionFcb);
}

extern IO_DISPATCH_TABLE TtyHostDispatch, TtySessionDispatch;

BSTATUS TtyInitializeTerminal(void* TerminalV, void* Context)
{
	BSTATUS Status;
	PTERMINAL Terminal = TerminalV;

	// TODO: get rid of the BufferSize parameter.
	PTERMINAL_INIT_CONTEXT InitContext = Context;
	(void) InitContext;

	Status = IoCreateMessageQueue(
		&Terminal->HostToSessionMessageQueue,
		TERMINAL_H2S_MQUEUE_FLAGS_COOKED,
		FILE_TYPE_CHARACTER_DEVICE,
		TERMINAL_BYTE_CAPACITY,
		TERMINAL_BYTES_FOR_WAKEUP,
		TERMINAL_MAX_MESSAGE_COUNT,
		TERMINAL_MAX_MESSAGE_LENGTH
	);

	if (FAILED(Status)) {
		return Status;
	}

	Status = IoCreateMessageQueue(
		&Terminal->SessionToHostMessageQueue,
		TERMINAL_S2H_MQUEUE_FLAGS,
		FILE_TYPE_CHARACTER_DEVICE,
		TERMINAL_BYTE_CAPACITY,
		TERMINAL_BYTES_FOR_WAKEUP,
		TERMINAL_MAX_MESSAGE_COUNT,
		TERMINAL_MAX_MESSAGE_LENGTH
	);

	if (FAILED(Status))
	{
		ObDereferenceObject(Terminal->HostToSessionMessageQueue);
		Terminal->HostToSessionMessageQueue = NULL;
		return Status;
	}

	Status = IoCreateFileObject(
		Terminal->HostToSessionMessageQueue->Fcb,
		&Terminal->HostToSessionPipe,
		IO_FILE_SEQUENTIAL_ONLY | IO_FILE_DISABLE_BUFFERING
	);

	if (FAILED(Status)) {
		goto Fail0;
	}

	Status = IoCreateFileObject(
		Terminal->SessionToHostMessageQueue->Fcb,
		&Terminal->SessionToHostPipe,
		IO_FILE_SEQUENTIAL_ONLY | IO_FILE_DISABLE_BUFFERING
	);

	if (FAILED(Status)) {
		ObDereferenceObject(Terminal->HostToSessionPipe);
		Terminal->HostToSessionPipe = NULL;
		goto Fail0;
	}

	Terminal->HostFcb = IoAllocateFcb(Terminal, &TtyHostDispatch, sizeof(TERMINAL_HOST), false);
	if (!Terminal->HostFcb)
	{
		Status = STATUS_INSUFFICIENT_MEMORY;
		goto Fail2;
	}

	Terminal->SessionFcb = IoAllocateFcb(Terminal, &TtySessionDispatch, sizeof(TERMINAL_SESSION), false);
	if (!Terminal->SessionFcb)
	{
		Status = STATUS_INSUFFICIENT_MEMORY;
		goto Fail3;
	}

	Terminal->HostFcb->FileType = FILE_TYPE_CHARACTER_DEVICE;
	Terminal->SessionFcb->FileType = FILE_TYPE_CHARACTER_DEVICE;

	PTERMINAL_HOST Host = (PTERMINAL_HOST) Terminal->HostFcb->Extension;
	PTERMINAL_HOST Session = (PTERMINAL_HOST) Terminal->SessionFcb->Extension;
	Host->Terminal = Terminal;
	Session->Terminal = Terminal;

	KeInitializeMutex(&Terminal->StateMutex, 0);

	// Initialize the terminal to a default state.
	Terminal->State.Local.RawMode = 0;
	Terminal->State.Local.InterruptOnBreak = 1;
	Terminal->State.Local.Echo = 1;
	Terminal->State.Input.IgnoreCR = 0;
	Terminal->State.Input.ConvertCRToNL = 0;
	Terminal->State.Input.ConvertNLToCR = 0;
	Terminal->State.Input.InputIsUTF8 = 0;
	Terminal->State.Output.ConvertNLToCRNL = 1;
	Terminal->State.Output.ConvertCRToNLOutput = 0;

#define CTRL(let) ((let) - '@')
#define DISABLED -1
	Terminal->State.Chars.EndOfFile = CTRL('D');
	Terminal->State.Chars.EndOfLine = '\n';
	Terminal->State.Chars.EndOfLine2 = DISABLED;
	Terminal->State.Chars.Erase = '\x7F';
	Terminal->State.Chars.Interrupt = CTRL('C');
	Terminal->State.Chars.EraseLine = CTRL('U');
	Terminal->State.Chars.EraseWord = CTRL('W');
	Terminal->State.Chars.Suspend = CTRL('Z');
#undef CTRL

	// Default bogus window width.  The terminal software should override this.
	Terminal->WindowSize.Width = 80;
	Terminal->WindowSize.Height = 25;

	Terminal->LineState.LineBufferPosition = 0;
	Terminal->LineState.LineBufferLength = 0;
	Terminal->LineState.TempBufferLength = 0;

#ifdef SECURE
	// Theoretically the structure is initialized to zero anyway.
	memset(Terminal->LineState.LineBuffer, 0, Terminal->LineState.LineBuffer);
	memset(Terminal->LineState.TempBuffer, 0, Terminal->LineState.TempBuffer);
#endif

	return STATUS_SUCCESS;

Fail3:
	IoFreeFcb(Terminal->HostFcb);
Fail2:
	ObDereferenceObject(Terminal->SessionToHostPipe);
	Terminal->SessionToHostPipe = NULL;
	ObDereferenceObject(Terminal->HostToSessionPipe);
	Terminal->HostToSessionPipe = NULL;
Fail0:
	ObDereferenceObject(Terminal->HostToSessionMessageQueue);
	Terminal->HostToSessionMessageQueue = NULL;
	Terminal->SessionToHostMessageQueue = NULL;
	ObDereferenceObject(Terminal->SessionToHostMessageQueue);

	return Status;
}

BSTATUS OSCheckIsTerminalFile(HANDLE FileHandle)
{
	BSTATUS Status;
	void* FileObjectV;
	Status = ObReferenceObjectByHandle(FileHandle, IoFileType, &FileObjectV);
	if (FAILED(Status))
		return Status;

	PFILE_OBJECT FileObject = FileObjectV;
	if (FileObject->Fcb->DispatchTable != &TtyHostDispatch &&
		FileObject->Fcb->DispatchTable != &TtySessionDispatch)
	{
		Status = STATUS_NOT_A_TERMINAL;
	}

	ObDereferenceObject(FileObjectV);
	return Status;
}
