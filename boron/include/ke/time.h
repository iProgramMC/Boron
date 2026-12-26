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

void KeSetCurrentTime(int64_t CurrentTime, bool UpdateRTC);

int64_t KeQueryCurrentTime();
