// 25 December 2026 - iProgramInCpp
#include <boron.h>
#include <string.h>

const char* ProgramName = "mv";

void ShowHelp()
{
	OSFPrintf(
		FILE_STANDARD_ERROR,
		"Usage: %s [old file name] [new file name]\n",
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

	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes1, Attributes2;

	OSInitializeObjectAttributes(&Attributes1);
	OSSetNameObjectAttributes(&Attributes1, ArgumentArray[1]);
	Attributes1.RootDirectory = OSGetCurrentDirectory();

	OSInitializeObjectAttributes(&Attributes2);
	OSSetNameObjectAttributes(&Attributes2, ArgumentArray[2]);
	Attributes2.RootDirectory = OSGetCurrentDirectory();

	Status = OSMoveFile(
		&Attributes1,
		&Attributes2
	);

	if (FAILED(Status)) {
		OSFPrintf(
			FILE_STANDARD_ERROR,
			"%s: cannot perform move from %s to %s: %s\n",
			ProgramName,
			ArgumentArray[1],
			ArgumentArray[2],
			RtlGetStatusString(Status)
		);
		return 1;
	}


	return 0;
}
