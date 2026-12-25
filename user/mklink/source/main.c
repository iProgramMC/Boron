// 25 December 2026 - iProgramInCpp
#include <boron.h>
#include <string.h>

const char* ProgramName = "mklink";

void ShowHelp()
{
	OSFPrintf(
		FILE_STANDARD_ERROR,
		"Usage: %s [-s] [old file name] [new file name]\n"
		"-s : Creates a symbolic link rather than a hard link.\n",
		ProgramName
	);
}

int main(int ArgumentCount, char** ArgumentArray)
{
	if (ArgumentCount > 0)
		ProgramName = ArgumentArray[0];

	if (ArgumentCount != 3)
	{
		ShowHelp();
		return 1;
	}

	HANDLE Handle;
	BSTATUS Status;
	IO_STATUS_BLOCK IoStatusBlock;
	OBJECT_ATTRIBUTES Attributes1, Attributes2;

	OSInitializeObjectAttributes(&Attributes1);
	OSSetNameObjectAttributes(&Attributes1, ArgumentArray[1]);
	Attributes1.RootDirectory = OSGetCurrentDirectory();

	OSInitializeObjectAttributes(&Attributes2);
	OSSetNameObjectAttributes(&Attributes2, ArgumentArray[2]);
	Attributes2.RootDirectory = OSGetCurrentDirectory();

	Status = OSCreateFile(
		&Handle,
		&Attributes1,
		&IoStatusBlock,
		0,       // FileAttributes
		0,       // AllocationSize
		IO_OPEN, // CreateDisposition
		IO_FILE_ANY_TYPE, // CreateOptions
		NULL,    // TargetName
		0        // TargetNameLength
	);

	if (FAILED(Status))
	{
		OSFPrintf(
			FILE_STANDARD_ERROR,
			"%s: cannot open %s: %s\n",
			ProgramName,
			ArgumentArray[1],
			RtlGetStatusString(Status)
		);
		return 1;
	}

	Status = OSCreateLink(
		Handle,
		&Attributes2
	);

	OSClose(Handle);

	if (FAILED(Status))
	{
		OSFPrintf(
			FILE_STANDARD_ERROR,
			"%s: cannot create link for %s to %s: %s\n",
			ProgramName,
			ArgumentArray[1],
			ArgumentArray[2],
			RtlGetStatusString(Status)
		);
		return 1;
	}

	return 0;
}
