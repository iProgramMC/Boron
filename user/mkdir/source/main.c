// 17 December 2026 - iProgramInCpp
#include <boron.h>
#include <string.h>

const char* ProgramName = "mkdir";

BSTATUS CreateDirectory(const char* PathName)
{
	HANDLE Handle = HANDLE_NONE;
	HANDLE CurrentDirectory = OSGetCurrentDirectory();
	OBJECT_ATTRIBUTES Attributes;
	OSInitializeObjectAttributes(&Attributes);
	OSSetNameObjectAttributes(&Attributes, PathName);
	Attributes.RootDirectory = CurrentDirectory;

	IO_STATUS_BLOCK Iosb;
	BSTATUS Status = OSCreateFile(
		&Handle,
		&Attributes,
		&Iosb,
		0, // FileAttributes
		0, // AllocationSize
		IO_CREATE,
		IO_FILE_DIRECTORY_FILE,
		NULL, // TargetName
		0     // TargetNameLength
	);

	if (FAILED(Status))
		return Status;

	OSClose(Handle);

	return Status;
}

void ShowHelp()
{
	OSFPrintf(
		FILE_STANDARD_ERROR,
		"Usage: %s [dir names to create]\n",
		ProgramName
	);
}

int main(int ArgumentCount, char** ArgumentArray)
{
	if (ArgumentCount > 0)
		ProgramName = ArgumentArray[0];

	if (ArgumentCount <= 1)
	{
		ShowHelp();
		return 1;
	}

	bool ReturnFailure = false;

	for (int i = 1; i < ArgumentCount; i++)
	{
		const char* DirName = ArgumentArray[i];
		BSTATUS Status = CreateDirectory(DirName);

		if (FAILED(Status))
		{
			OSFPrintf(FILE_STANDARD_ERROR, "%s: %s: %s\n", ProgramName, DirName, RtlGetStatusString(Status));
			ReturnFailure = true;
		}
	}

	return ReturnFailure ? 1 : 0;
}
