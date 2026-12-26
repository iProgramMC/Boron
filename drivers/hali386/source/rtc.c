/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	halx86/source/rtc.c

Abstract:
	This module implements callback routines for the Real Time Clock.

Author:
	iProgramInCpp - 26 December 2026
***/
#include "hali.h"
#include "pio.h"
#include <rtl/time.h>
#include <string.h>

#define CURRENT_CENTURY 20

#define CMOS_RSEL 0x70
#define CMOS_DATA 0x71

static uint8_t HalReadCmosRegister(int Register)
{
	KePortWriteByte(CMOS_RSEL, Register);
	return KePortReadByte(CMOS_DATA);
}

/*
static void HalWriteCmosRegister(int Register, uint8_t Data)
{
	KePortWriteByte(CMOS_RSEL, Register);
	KePortWriteByte(CMOS_DATA, Data);
}
*/

static void HalWaitForCmosUpdate()
{
	uint8_t Status;
	int Timeout = 100000;
	do {
		Status = HalReadCmosRegister(0x0A);
	}
	while ((Status & 0x80) && (Timeout--) != 0);

	if (Timeout == 0) {
		DbgPrint("HalWaitForCmosUpdate: Waited too long (broken hardware!?)");
	}
}

// note: this reads the BARE values, and nothing else.
static void HalReadTimeFieldsFromCmos(PTIME_FIELDS TimeFields)
{
	TimeFields->Seconds = HalReadCmosRegister(0x00);
	TimeFields->Minutes = HalReadCmosRegister(0x02);
	TimeFields->Hours   = HalReadCmosRegister(0x04);
	TimeFields->Day     = HalReadCmosRegister(0x07);
	TimeFields->Month   = HalReadCmosRegister(0x08);
	TimeFields->Year    = HalReadCmosRegister(0x09);
	TimeFields->Microseconds = 0;
}

static uint8_t HalBcdToDecimal(uint8_t Bcd)
{
	return (Bcd >> 4) * 10 + (Bcd & 0xF);
}

static uint8_t HalBcdToDecimalHours(uint8_t BcdHours)
{
	return (BcdHours & 0x80) | (((BcdHours & 0x70) >> 4) * 10 + (BcdHours & 0xF));
}

int64_t HalQueryRealTimeClock()
{
	TIME_FIELDS TimeFields, TimeFields2;

	HalWaitForCmosUpdate();
	HalReadTimeFieldsFromCmos(&TimeFields);

	int Timeout = 100000;
	do
	{
		TimeFields2 = TimeFields;
		HalWaitForCmosUpdate();
		HalReadTimeFieldsFromCmos(&TimeFields);
	}
	while (memcmp(&TimeFields, &TimeFields2, sizeof(TimeFields)) != 0 && (Timeout--) != 0);

	if (Timeout == 0) {
		DbgPrint("HalWaitForCmosUpdate: The time has been changing for too long (broken or slow hardware!?)");
	}

	uint8_t RegisterB = HalReadCmosRegister(0x0B);

	if (~RegisterB & 0x04)
	{
		// Convert BCD to decimal.
		TimeFields.Seconds = HalBcdToDecimal(TimeFields.Seconds);
		TimeFields.Minutes = HalBcdToDecimal(TimeFields.Minutes);
		TimeFields.Hours   = HalBcdToDecimalHours(TimeFields.Hours);
		TimeFields.Day     = HalBcdToDecimal(TimeFields.Day);
		TimeFields.Month   = HalBcdToDecimal(TimeFields.Month);
		TimeFields.Year    = HalBcdToDecimal(TimeFields.Year);
	}

	if ((~RegisterB & 0x02) && (TimeFields.Hours & 0x80))
	{
		// Turn 12-hour time into 24-hour time.
		TimeFields.Hours = ((TimeFields.Hours & 0x7F) + 12) % 24;
	}

	// TODO: Support reading from the century register, after parsing ACPI tables.
	TimeFields.Year += CURRENT_CENTURY * 100;

	int64_t Time = 0;
	bool Result = RtlTimeFieldsToTime(&TimeFields, &Time);

	if (!Result)
	{
		DbgPrint(
			"Warning: Time fields %d/%02d/%02d %02d:%02d:%02d.%06d cannot be converted to "
			"native time format.  Using Jan 2000 + tick count.",
			TimeFields.Year,
			TimeFields.Month,
			TimeFields.Day,
			TimeFields.Hours,
			TimeFields.Minutes,
			TimeFields.Seconds,
			TimeFields.Microseconds
		);

		// this isn't safe, but it really doesn't matter.
		Time += HalGetTickCount() * 1000000LL / HalGetTickFrequency();
	}

	// I'm goin' down to the caller, gonna have myself a Time
	return Time;
}

void HalSetRealTimeClock(int64_t Time)
{
	// TODO
	DbgPrint("HalSetRealTimeClock: TODO (%lld)", Time);
}
