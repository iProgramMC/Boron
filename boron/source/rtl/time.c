/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	rtl/time.c

Abstract:
	This module implements the time utility APIs in Boron.
	More specifically, we implement conversion arithmetic for the
	Gregorian calendar, which most of this operating system's users
	will likely be familiar with.

Author:
	iProgramInCpp - 26 December 2026
***/
#include <main.h>
#include <rtl/time.h>
#include <rtl/assert.h>

static uint16_t RtlDaysByMonth[] = {
	0, // Invalid Month
	0,
	31,
	31+28,
	31+28+31,
	31+28+31+30,
	31+28+31+30+31,
	31+28+31+30+31+30,
	31+28+31+30+31+30+31,
	31+28+31+30+31+30+31+31,
	31+28+31+30+31+30+31+31+30,
	31+28+31+30+31+30+31+31+30+31,
	31+28+31+30+31+30+31+31+30+31+30,
	31+28+31+30+31+30+31+31+30+31+30+31, // all months
};

static uint8_t RtlDaysPerMonthInFourYearCycle[] = {
	31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
	31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
	31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
	31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
};

static const int64_t DaysInNormalYear = 365;

static const int64_t MicrosecondsPerDay = 1000000LL * 60 * 60 * 24;

// A year has 365 (or 366 if leap) days. On top of that, add 97 leap days for each
// leap year: all the leap days excluding years divisible by 100 but not by 400.
static const int64_t DaysIn400Years = 365 * 400 + 97;

bool RtlTimeToTimeFields(int64_t InTime, PTIME_FIELDS OutTimeFields)
{
	UNUSED int64_t OriginalInTime = InTime;
	int64_t TimeWithinADay = InTime % MicrosecondsPerDay;
	InTime /= MicrosecondsPerDay;

	if (TimeWithinADay < 0) {
		TimeWithinADay += MicrosecondsPerDay;
		InTime -= 1;
	}

	// Decode the hour, minute, and second fields.  There aren't any special rules for these.
	// (Other than leap seconds, but for those, we do what basically every other developer has
	//  done. Which is to pretend they don't exist and rely on the time authority to compensate
	//  for their existence instead.)
	//
	// Note: TimeWithinADay >= 0, because we compensated for that earlier.
	ASSERT(TimeWithinADay >= 0);
	OutTimeFields->Microseconds = (uint32_t)(TimeWithinADay % 1000000LL);
	TimeWithinADay /= 1000000LL;

	OutTimeFields->Seconds = TimeWithinADay % 60;
	OutTimeFields->Minutes = TimeWithinADay / 60 % 60;
	OutTimeFields->Hours = TimeWithinADay / 3600 % 60;

	int64_t NumberOf400YearCycles = InTime / DaysIn400Years;
	InTime %= DaysIn400Years;

	if (NumberOf400YearCycles < -81 || NumberOf400YearCycles > 81) {
		// This date is unrepresentable using time fields, sorry.
		DbgPrint("RtlTimeToTimeFields: Unrepresentable date %lld", OriginalInTime);
		return false;
	}

	if (InTime < 0) {
		InTime += DaysIn400Years;
		NumberOf400YearCycles--;
	}

	// The weekday can be calculated now, and it's really simple.
	// (January 1st, 2000 was on a Saturday.)
	OutTimeFields->WeekDay = (uint8_t)((InTime + 6) % 7);

	// InTime is now a positive capped number, and we can now pretend it sits between 2000
	// and 2399 inclusive.

	// Check if the date is after 2100.  If so, we'll need to add an extra fake leap-day.
	if (InTime >= 100 * 365 + 25)
	{
		int64_t InTime2 = InTime - (100 * 365 + 25);
		int64_t TimeWithinNLYCentury = InTime2 % (100 * 365 + 24);
		int CenturyNumber = InTime2 / (100 * 365 + 24);

		// Compensate for the fake 29/02's for previous centuries.
		InTime += CenturyNumber;

		// February 28th would be day #58 considering January 1st as day #0.
		if (TimeWithinNLYCentury > 58) {
			InTime++;
		}
	}

	// Now, the year calculation is a LOT easier when you have leap days every 4 years.
	int64_t NumberOf4YearCycles = InTime / (4 * 365 + 1);
	InTime %= (4 * 365 + 1);

	int MonthNumber = 0;
	while (InTime >= RtlDaysPerMonthInFourYearCycle[MonthNumber]) {
		InTime -= RtlDaysPerMonthInFourYearCycle[MonthNumber];
		MonthNumber++;
	}

	int64_t NumberOf400YearCycles16 = (int16_t) NumberOf400YearCycles;

	OutTimeFields->Year = 2000 + NumberOf400YearCycles16 * 400 + NumberOf4YearCycles * 4 + MonthNumber / 12;
	OutTimeFields->Month = 1 + MonthNumber % 12;
	OutTimeFields->Day = 1 + (uint8_t) InTime;

	return true;
}

bool RtlIsLeapYear(int Year)
{
	if (Year % 400 == 0)
		return true;

	return Year % 4 == 0 && Year % 100 != 0;
}

bool RtlTimeFieldsToTime(PTIME_FIELDS TimeFields, int64_t* OutTime)
{
	// Check validity.
	if (TimeFields->Month < 1 || TimeFields->Month > 12) {
		return false;
	}

	int MaxDay = RtlDaysByMonth[TimeFields->Month + 1] - RtlDaysByMonth[TimeFields->Month];
	if (TimeFields->Month == 2 && RtlIsLeapYear(TimeFields->Year))
		MaxDay++;

	if (TimeFields->Day < 1 ||
		TimeFields->Day > MaxDay ||
		TimeFields->Hours >= 24 ||
		TimeFields->Minutes >= 60 ||
		TimeFields->Seconds >= 60) {
		return false;
	}

	int64_t Time = 0;

	Time += TimeFields->Microseconds;
	Time += TimeFields->Seconds * 1000000LL;
	Time += TimeFields->Minutes * 60 * 1000000LL;
	Time += TimeFields->Hours * 3600 * 1000000LL;

	int64_t Day = 0;

	int16_t YearsSince2000 = TimeFields->Year - 2000;
	int16_t Nr400YearCycle = YearsSince2000 / 400;
	int16_t YearInCycle = YearsSince2000 % 400;
	if (YearInCycle < 0) {
		YearInCycle += 400;
		Nr400YearCycle--;
	}

	int LeapYearCount = (YearInCycle + 3) / 4 - (YearInCycle + 99) / 100 + (YearInCycle > 0);

	Day += YearInCycle * DaysInNormalYear;
	Day += LeapYearCount;
	Day += (TimeFields->Day - 1);
	Day += Nr400YearCycle * DaysIn400Years;
	Day += RtlDaysByMonth[TimeFields->Month];

	if (TimeFields->Month > 2 && RtlIsLeapYear(TimeFields->Year)) {
		Day++;
	}

	Time += Day * 86400 * 1000000LL;

	*OutTime = Time;
	return true;
}
