// 10 November 2025 - iProgramInCpp
#include <boron.h>
#include <string.h>

#define CHECK_FAILURE() do { \
	if (FAILED(Status)) {    \
		DbgPrint("Failure on line %d: %s (%d)", __LINE__, RtlGetStatusString(Status), Status); \
		OSExitProcess(1);    \
	}                        \
} while (0)

#include <rtl/time.h>

static int64_t StringToInt64(const char* Str)
{
	bool Negative = false;
	int64_t Value = 0;

	if (*Str == '-') {
		Str++;
		Negative = true;
	}

	while (*Str != 0)
	{
		if (*Str < '0' || *Str > '9') {
			Str++;
			continue;
		}

		Value = Value * 10 + (*Str - '0');
		Str++;
	}

	return Negative ? -Value : Value;
}

void ShowHelp()
{
	OSFPrintf(
		FILE_STANDARD_ERROR,
		"Usage: test [time value to test with]\n"
		"Or:    test * [year] [month] [day] <hours> <minutes> <seconds> <microseconds>\n"
		"Note: Time value is converted from unix time stamp format to native format\n"
	);
}

int main(int ArgumentCount, char** ArgumentArray)
{
	if (ArgumentCount < 2)
	{
		ShowHelp();
		return 1;
	}

	int64_t Time = 0;
	TIME_FIELDS TimeFields;

	memset(&TimeFields, 0, sizeof(TimeFields));

	if (strcmp(ArgumentArray[1], "*") == 0)
	{
		if (ArgumentCount < 5) {
			ShowHelp();
			return 1;
		}

		TimeFields.Year  = (int16_t) StringToInt64(ArgumentArray[2]);
		TimeFields.Month = (uint8_t) StringToInt64(ArgumentArray[3]);
		TimeFields.Day   = (uint8_t) StringToInt64(ArgumentArray[4]);

		if (ArgumentCount >= 6) TimeFields.Hours        = (uint8_t) StringToInt64(ArgumentArray[5]);
		if (ArgumentCount >= 7) TimeFields.Minutes      = (uint8_t) StringToInt64(ArgumentArray[6]);
		if (ArgumentCount >= 8) TimeFields.Seconds      = (uint8_t) StringToInt64(ArgumentArray[7]);
		if (ArgumentCount >= 9) TimeFields.Microseconds = (uint32_t) StringToInt64(ArgumentArray[8]);

		bool Result = RtlTimeFieldsToTime(&TimeFields, &Time);
		if (!Result) {
			OSFPrintf(FILE_STANDARD_ERROR, "Error, invalid time\n");
			return 1;
		}

		OSPrintf("Integer representation: %lld\n", Time);

		// Convert to Unix timestamp
		Time /= 1000000;
		Time += 946684800;

		OSPrintf("Unix time representation: %lld\n", Time);

		//return 1;
		OSPrintf("Converting back, to test data loss...\n");
	}
	else
	{
		Time = StringToInt64(ArgumentArray[1]);
	}

	// convert to Boron native format here
	Time -= 946684800;
	Time *= 1000000;

	bool Result = RtlTimeToTimeFields(Time, &TimeFields);

	if (!Result) {
		OSFPrintf(FILE_STANDARD_ERROR, "Error, unrepresentable time\n");
		return 1;
	}

	OSPrintf("Integer representation: %lld\n", Time);
	OSPrintf(
		"Time representation: %04d/%02d/%02d  %02d:%02d:%02d.%06d (weekday %d)\n",
		TimeFields.Year,
		TimeFields.Month,
		TimeFields.Day,
		TimeFields.Hours,
		TimeFields.Minutes,
		TimeFields.Seconds,
		TimeFields.Microseconds,
		TimeFields.WeekDay
	);

	return 0;

#if 0
	// write my own test code here
	void* BaseAddress = NULL;
	size_t RegionSize1 = 1024 * 1024;
	BSTATUS Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress,
		&RegionSize1,
		MEM_COMMIT | MEM_RESERVE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("OSAllocateVirtualMemory returned base address %p.", BaseAddress);

#if 0
	// split the range in two
	void* BaseAddress2 = (uint8_t*)BaseAddress + 32 * 1024;
	size_t RegionSize2 = 960 * 1024;
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress2,
		&RegionSize2,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Split succeeded. BaseAddress2: %p", BaseAddress2);
#else
	// test the partial free
	void* BaseAddress2 = (uint8_t*)BaseAddress + 32 * 1024;
	size_t RegionSize2 = 960 * 1024;
	Status = OSFreeVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		BaseAddress2,
		RegionSize2,
		MEM_RELEASE | MEM_PARTIAL
	);
	CHECK_FAILURE();
	DbgPrint("Split succeeded.");

	// the forbidden memset
	//memset(BaseAddress2, 0, RegionSize2);

	// reallocate this mapping
	BaseAddress2 = (uint8_t*)BaseAddress + 32 * 1024;
	RegionSize2 = 960 * 1024;
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress2,
		&RegionSize2,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Split succeeded. BaseAddress2: %p", BaseAddress2);
#endif

	// override the newly allocated range on either side
	size_t RegionSize3 = 64 * 1024, RegionSize4 = 64 * 1024;
	void* BaseAddress3 = BaseAddress2, *BaseAddress4 = (uint8_t*)BaseAddress2 + RegionSize2 - RegionSize4;
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress3,
		&RegionSize3,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Left side overlap succeeded. BaseAddress3: %p", BaseAddress3);

	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress4,
		&RegionSize4,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Right side overlap succeeded. BaseAddress3: %p", BaseAddress4);

	// map the entire center.
	void* BaseAddress5 = (uint8_t*)BaseAddress3 + RegionSize3;
	size_t RegionSize5 = RegionSize2 - RegionSize3 - RegionSize4;
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress5,
		&RegionSize5,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Full overlap succeeded. BaseAddress5: %p", BaseAddress5);

	// well this isn't what I meant to test at first, but this caught a bug so
	// I am keeping it.
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress5,
		&RegionSize5,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Remap the same memory succeeded. BaseAddress5: %p", BaseAddress5);

	// how about remapping the entire region PLUS some free space?
	void* BaseAddress6 = BaseAddress;
	size_t RegionSize6 = RegionSize1 + 512 * 1024;
	Status = OSAllocateVirtualMemory(
		CURRENT_PROCESS_HANDLE,
		&BaseAddress6,
		&RegionSize6,
		MEM_COMMIT | MEM_RESERVE | MEM_FIXED | MEM_OVERRIDE,
		PAGE_READ | PAGE_WRITE
	);
	CHECK_FAILURE();
	DbgPrint("Full overlap + free space succeeded. BaseAddress6: %p   RegionSize6: %zu", BaseAddress6, RegionSize6);

	memset(BaseAddress6, 0, RegionSize6);
	DbgPrint("Memset of the entire region succeeded. BaseAddress6: %p", BaseAddress6);

	PPEB Peb = OSGetCurrentPeb();
	while (true)
	{
		OSPrintf("Type something in: ");

		char Buffer[500];
		IO_STATUS_BLOCK Iosb;
		BSTATUS Status = OSReadFile(&Iosb, Peb->StandardInput, 0, Buffer, sizeof Buffer - 1, IO_RW_FINISH_ON_NEWLINE);
		if (IOFAILED(Status))
		{
			OSPrintf("FAILED to read: %s\n", RtlGetStatusString(Status));
			OSSleep(2000);
		}

		if (FAILED(Status) && !IOFAILED(Status))
			DbgPrint("Note: read finished early: %s", RtlGetStatusString(Status));

		Buffer[sizeof Buffer - 1] = 0;
		Buffer[Iosb.BytesRead] = 0;
		OSPrintf("You typed in: '%s'.\n", Buffer);

		if (memcmp(Buffer, "exitplease", 10) == 0)
			break;
	}

	return 0;
#endif
}
