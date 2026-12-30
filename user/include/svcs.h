#pragma once

// NOTE: Do not include bare! Always include "boron.h".

#ifdef __cplusplus
extern "C" {
#endif

BSTATUS OSAcceptConnectPort(
	PHANDLE OutPortHandle,
	void* PortContext,
	PPORT_MESSAGE ConnectionRequest,
	bool AcceptConnection,
	PPORT_VIEW InOutServerView,
	PREMOTE_PORT_VIEW OutClientView
);

BSTATUS OSAllocateVirtualMemory(
	HANDLE ProcessHandle,
	void** BaseAddressInOut,
	size_t* RegionSizeInOut,
	int AllocationType,
	int Protection
);

BSTATUS OSCheckIsTerminalFile(HANDLE FileHandle);

BSTATUS OSCheckIsValidHandle(HANDLE Handle);

BSTATUS OSClose(HANDLE Handle);

BSTATUS OSCloseAllUninheritableHandles();

BSTATUS OSCompleteConnectPort(
	HANDLE PortHandle
);

BSTATUS OSConnectPort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES InPortName,
	PPORT_VIEW InOutClientView,
	PREMOTE_PORT_VIEW OutServerView
);

#ifdef IS_BORON_DLL

BSTATUS OSCreateFileCall(
	PHANDLE OutFileHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PIO_STATUS_BLOCK IoStatusBlock,
	uint32_t CreateDisposition,
	uint32_t CreateOptions,
	PCREATE_FILE_PARAMS ExtraParamsUser
);

#endif

BSTATUS OSCreateEvent(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes, int EventType, bool State);

BSTATUS OSCreateLink(HANDLE FileHandle, POBJECT_ATTRIBUTES DestinationPath);

BSTATUS OSCreateMutex(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes);

BSTATUS OSCreatePipe(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes, size_t BufferSize, bool NonBlock);

BSTATUS OSCreatePort(
	PHANDLE OutPortHandle,
	POBJECT_ATTRIBUTES ObjectAttributes
);

#ifdef IS_BORON_DLL

BSTATUS OSCreateProcessInternal(
	PHANDLE OutHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	HANDLE ParentProcessHandle,
	bool InheritHandles,
	bool DeepCloneHandles
);

#endif

BSTATUS OSCreateTerminal(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes, size_t BufferSize);

BSTATUS OSCreateTerminalIoHandles(PHANDLE OutHostHandle, PHANDLE OutSessionHandle, HANDLE TerminalHandle);

BSTATUS OSCreateThread(
	PHANDLE OutHandle,
	HANDLE ProcessHandle,
	POBJECT_ATTRIBUTES ObjectAttributes,
	PKTHREAD_START ThreadStart,
	void* ThreadContext,
	bool CreateSuspended
);

BSTATUS OSDeleteFile(POBJECT_ATTRIBUTES ObjectAttributes, uint32_t Flags);

BSTATUS OSDeviceIoControl(
	HANDLE FileHandle,
	int IoControlCode,
	void* InBuffer,
	size_t InBufferSize,
	void* OutBuffer,
	size_t OutBufferSize
);

BSTATUS OSDuplicateHandle(HANDLE SourceHandle, HANDLE DestinationProcessHandle, PHANDLE OutNewHandle, int OpenFlags);

#ifdef IS_BORON_DLL

NO_RETURN void OSExitProcessInternal(int ExitCode);

#endif

NO_RETURN void OSExitProcess(int ExitCode);

NO_RETURN void OSExitThread();

BSTATUS OSFlushFileCache(HANDLE FileHandle);

BSTATUS OSFlushVirtualMemory(
	HANDLE ProcessHandle,
	void* BaseAddress,
	size_t RegionSize,
	bool Async
);

BSTATUS OSForkProcessInternal(PHANDLE OutChildHandle);

BSTATUS OSFreeVirtualMemory(
	HANDLE ProcessHandle,
	void* BaseAddress,
	size_t RegionSize,
	int FreeType
);

BSTATUS OSGetAlignmentFile(HANDLE Handle, size_t* AlignmentOut);

void* OSGetCurrentPebInternal();

void* OSGetCurrentTebInternal();

BSTATUS OSGetExitCodeProcess(HANDLE ProcessHandle, int* ExitCodeOut);

BSTATUS OSGetLengthFile(HANDLE FileHandle, uint64_t* Length);

BSTATUS OSGetMappedFileHandle(PHANDLE OutHandle, HANDLE ProcessHandle, uintptr_t Address);

BSTATUS OSGetTickCount(uint64_t* TickCount);

BSTATUS OSGetTickFrequency(uint64_t* TickFrequency);

BSTATUS OSGetVersionNumber(int* VersionNumber);

BSTATUS OSListenPort(
	HANDLE PortHandle,
	PPORT_MESSAGE OutConnectionRequest,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSMapViewOfObject(
	HANDLE ProcessHandle,
	HANDLE MappedObject,
	void** BaseAddressInOut,
	size_t ViewSize,
	int AllocationType,
	uint64_t SectionOffset,
	int Protection
);

BSTATUS OSMoveFile(POBJECT_ATTRIBUTES SourcePath, POBJECT_ATTRIBUTES DestinationPath);

BSTATUS OSOpenEvent(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes);

BSTATUS OSOpenMutex(PHANDLE OutHandle, POBJECT_ATTRIBUTES ObjectAttributes);

BSTATUS OSOutputDebugString(const char* String, size_t StringLength);

BSTATUS OSPulseEvent(HANDLE EventHandle);

BSTATUS OSQueryEvent(HANDLE EventHandle, int* EventState);

BSTATUS OSQueryMutex(HANDLE MutexHandle, int* MutexState);

BSTATUS OSQuerySystemInformation(
	uint32_t QueryType,
	void* UserBuffer,
	size_t UserBufferSize,
	size_t* SizeOfReturnedDataOut
);

BSTATUS OSQueryTimeOfDay(int64_t* OutTimeOfDay);

BSTATUS OSQueryVirtualMemoryInformation(
	HANDLE ProcessHandle,
	PVIRTUAL_MEMORY_INFORMATION OutInformation,
	uintptr_t VirtualAddress
);

BSTATUS OSReadDirectoryEntries(PIO_STATUS_BLOCK Iosb, HANDLE FileHandle, size_t DirectoryEntryCount, PIO_DIRECTORY_ENTRY DirectoryEntries);

BSTATUS OSReadFile(PIO_STATUS_BLOCK Iosb, HANDLE Handle, uint64_t ByteOffset, void* Buffer, size_t Length, uint32_t Flags);

BSTATUS OSReadVirtualMemory(HANDLE ProcessHandle, void* DestinationAddress, const void* SourceAddress, size_t ByteCount);

BSTATUS OSReleaseMutex(HANDLE MutexHandle);

BSTATUS OSReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE ReplyMessage
);

BSTATUS OSReplyWaitReceivePort(
	HANDLE PortHandle,
	void** OutPortContext,
	PPORT_MESSAGE InReplyMessage,
	PPORT_MESSAGE OutReceiveMessage,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSReplyWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE InOutReplyMessage,
	bool Alertable,
	int TimeoutMS
);

BSTATUS OSRequestPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage
);

BSTATUS OSRequestWaitReplyPort(
	HANDLE PortHandle,
	PPORT_MESSAGE RequestMessage,
	PPORT_MESSAGE OutReplyMessage,
	bool AlertableWait,
	int TimeoutMS
);

BSTATUS OSResetEvent(HANDLE EventHandle);

BSTATUS OSSeekFile(HANDLE FileHandle, int64_t Offset, int Whence, uint64_t* NewOutOffset);

BSTATUS OSSetCurrentPeb(void* Ptr);

BSTATUS OSSetCurrentTeb(void* Ptr);

BSTATUS OSSetEvent(HANDLE EventHandle);

BSTATUS OSSetExitCode(int ExitCode);

BSTATUS OSSetImageNameProcess(HANDLE ProcessHandle, const char* ImageName, size_t ImageNameLength);

BSTATUS OSSetLengthFile(HANDLE Handle, uint64_t* OldLength, uint64_t NewLength);

BSTATUS OSSetPebProcess(HANDLE ProcessHandle, void* PebPtr);

BSTATUS OSSetSuspendedThread(HANDLE ThreadHandle, bool IsSuspended);

BSTATUS OSSetTimeOfDay(int64_t* InTimeOfDay);

BSTATUS OSShutDownSystem(void);

BSTATUS OSSleep(int Milliseconds);

BSTATUS OSTerminateThread(HANDLE ThreadHandle);

BSTATUS OSTouchFile(HANDLE Handle, bool IsWrite);

BSTATUS OSWaitForMultipleObjects(
	int ObjectCount,
	PHANDLE ObjectsArray,
	int WaitType,
	bool Alertable,
	int TimeoutMS
);

BSTATUS OSWaitForSingleObject(HANDLE Handle, bool Alertable, int TimeoutMS);

BSTATUS OSWriteFile(PIO_STATUS_BLOCK Iosb, HANDLE Handle, uint64_t ByteOffset, const void* Buffer, size_t Length, uint32_t Flags, uint64_t* OutSize);

BSTATUS OSWriteVirtualMemory(HANDLE ProcessHandle, void* DestinationAddress, const void* SourceAddress, size_t ByteCount);

#ifdef __cplusplus
}
#endif
