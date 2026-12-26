// 26 December 2026 - iProgramInCpp
#include <boron.h>
#include <string.h>
#include <rtl/time.h>

const char* ProgramName = "date";

static const char* const Weekdays[] = {
	"Sunday",
	"Monday",
	"Tuesday",
	"Wednesday",
	"Thursday",
	"Friday",
	"Saturday",
};

int main(int ArgumentCount, char** ArgumentArray)
{
	// TODO: allow setting the time, too.
	if (ArgumentCount > 0) {
		ProgramName = ArgumentArray[1];
	}

	BSTATUS Status;
	int64_t Time = 0;
	Status = OSQueryTimeOfDay(&Time);
	if (FAILED(Status)) {
		OSFPrintf(FILE_STANDARD_ERROR, "%s: cannot fetch local time: %s", ProgramName, RtlGetStatusString(Status));
		return 1;
	}

	TIME_FIELDS TimeFields;
	bool Result = RtlTimeToTimeFields(Time, &TimeFields);
	if (!Result) {
		OSFPrintf(FILE_STANDARD_ERROR, "%s: current time of %lld is unrepresentable", ProgramName, Time);
		return 1;
	}

	OSPrintf(
		"Today is %04d/%02d/%02d %02d:%02d:%02d.%06d (%s)\n",
		TimeFields.Year,
		TimeFields.Month,
		TimeFields.Day,
		TimeFields.Hours,
		TimeFields.Minutes,
		TimeFields.Seconds,
		TimeFields.Microseconds,
		Weekdays[TimeFields.WeekDay]
	);

	return 0;
}
