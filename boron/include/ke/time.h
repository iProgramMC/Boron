/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ke/time.h

Abstract:
	This header file contains definitions regarding the management
	of the real time clock in Boron.

Author:
	iProgramInCpp - 26 December 2026
***/
#pragma once

#include <main.h>

#define C_UPDATE_FROM_RTC_KEY ((int64_t) 0x8000000000000000ULL)

void KeSetCurrentTime(int64_t CurrentTime, bool UpdateRTC);

int64_t KeQueryCurrentTime();
