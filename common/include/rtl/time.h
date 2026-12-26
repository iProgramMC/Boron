/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ttys.h

Abstract:
	This header file contains the publicly exposed structure
	definitions for Boron's time utility routines.

Author:
	iProgramInCpp - 26 December 2026
***/
#pragma once

#include <main.h>

//
// Time in Boron is represented as a 64-bit signed amount of microseconds
// since January 1st, 2000.  This scheme will last about 292 thousand years,
// but the time conversion routines will expire in less than a tenth of that.
// Who knows if this code will even exist for one ten-thousandth of this
// amount?
//

typedef struct
{
	int16_t Year;    // e.g. 2000-2999
	uint8_t Month;   // 1-12, 1 = January
	uint8_t Day;     // 1-31
	uint8_t WeekDay; // 0-7, 0 = Sunday
	uint8_t Hours;   // 0-23
	uint8_t Minutes; // 0-59
	uint8_t Seconds; // 0-59
	uint32_t Microseconds; // 0-999999
}
TIME_FIELDS, *PTIME_FIELDS;

bool RtlTimeFieldsToTime(PTIME_FIELDS TimeFields, int64_t* OutTime);

bool RtlTimeToTimeFields(int64_t InTime, PTIME_FIELDS OutTimeFields);
