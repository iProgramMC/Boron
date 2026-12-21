// 21 December 2026 - iProgramInCpp
#include <boron.h>
#include <string.h>

const char* ProgramName = "delete";

uint32_t DeleteFlags = IO_FORBID_DIRECTORY_DELETION;

BSTATUS DeleteFile(const char* PathName)
{
	HANDLE CurrentDirectory = OSGetCurrentDirectory();
	OBJECT_ATTRIBUTES Attributes;
	OSInitializeObjectAttributes(&Attributes);
	OSSetNameObjectAttributes(&Attributes, PathName);
	Attributes.RootDirectory = CurrentDirectory;

	BSTATUS Status = OSDeleteFile(
		&Attributes,
		DeleteFlags  // Flags
	);

	if (FAILED(Status))
		return Status;

	return Status;
}

void ShowHelp()
{
	OSFPrintf(
		FILE_STANDARD_ERROR,
		"Usage: %s [-d] [file names to delete]\n"
		"-d : Allow deletion of empty directories\n",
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
		if (strcmp(ArgumentArray[i], "-h") == 0 ||
			strcmp(ArgumentArray[i], "--help") == 0)
		{
			ShowHelp();
			continue;
		}

		if (strcmp(ArgumentArray[i], "-d") == 0)
		{
			DeleteFlags &= ~IO_FORBID_DIRECTORY_DELETION;
			continue;
		}

		const char* DirName = ArgumentArray[i];
		BSTATUS Status = DeleteFile(DirName);

		if (FAILED(Status))
		{
			OSFPrintf(FILE_STANDARD_ERROR, "%s: %s: %s\n", ProgramName, DirName, RtlGetStatusString(Status));
			ReturnFailure = true;
		}
	}

	return ReturnFailure ? 1 : 0;
}
