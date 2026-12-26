/***
	The Boron Operating System
	Copyright (C) 2025 iProgramInCpp

Module name:
	ke/version.c

Abstract:
	This module implements time related system services.

Author:
	iProgramInCpp - 6 October 2025
***/
#include <ke.h>
#include <mm.h>
#include <hal.h>

static KSPIN_LOCK KiTimeSpinLock;
static volatile int64_t  KiStartingRealTime;
static volatile uint64_t KiStartingTickCount;

void KeSetCurrentTime(int64_t CurrentTime, bool UpdateRTC)
{
	KIPL Ipl;
	KeAcquireSpinLock(&KiTimeSpinLock, &Ipl);

	KiStartingRealTime = CurrentTime;
	KiStartingTickCount = HalGetTickCount();

	if (UpdateRTC) {
		HalSetRealTimeClock(CurrentTime);
	}

	KeReleaseSpinLock(&KiTimeSpinLock, Ipl);
}

int64_t KeQueryCurrentTime()
{
	// TODO: don't contend on a spin lock
	KIPL Ipl;
	KeAcquireSpinLock(&KiTimeSpinLock, &Ipl);

	int64_t StartTime = KiStartingRealTime;
	uint64_t StartTickCount = KiStartingTickCount;

	KeReleaseSpinLock(&KiTimeSpinLock, Ipl);

	uint64_t CurrentTickCount = HalGetTickCount();

	uint64_t Difference = CurrentTickCount - StartTickCount;

	// Can overflow occur here?  Yes, it can.  Assuming a tickrate of 1 billion tps,
	// it would take about 18446 seconds, or about 5 hours, to overflow.
	//
	// However, we will have a thread that periodically syncs the starting real time
	// with the RTC in hardware.  This will have the added benefit of mitigating
	// potential timer drift.
	//
	// Despite all this, I'll still introduce a warning here in order to prevent overflow
	// from becoming a catastrophe.
	if (Difference < 18446744073700ULL)
	{
		Difference = Difference * 1000000ULL / HalGetTickFrequency();
	}
	else if (Difference < 18446744073700000ULL)
	{
		// It's unlikely anyone will ever see this.
		DbgPrint(
			"KeQueryCurrentTime WARNING: Returning time with millisecond-level precision to "
			"avert an overflow.  Is our time synchronization thread even alive?"
		);
		Difference = Difference * 1000ULL / HalGetTickFrequency() * 1000ULL;
	}
	else
	{
		// It's ESPECIALLY unlikely anyone will ever see THIS.
		DbgPrint(
			"KeQueryCurrentTime WARNING: Returning time with second-level precision to "
			"avert an overflow.  Is our time synchronization thread even alive?"
		);
		Difference = Difference / HalGetTickFrequency() * 1000000ULL;
	}

	return StartTime + Difference;
}

BSTATUS OSGetTickCount(uint64_t* TickCount)
{
	uint64_t Ticks = HalGetTickCount();
	return MmSafeCopy(TickCount, &Ticks, sizeof(uint64_t), KeGetPreviousMode(), true);
}

BSTATUS OSGetTickFrequency(uint64_t* TickFrequency)
{
	uint64_t Frequency = HalGetTickFrequency();
	return MmSafeCopy(TickFrequency, &Frequency, sizeof(uint64_t), KeGetPreviousMode(), true);
}

BSTATUS OSQueryTimeOfDay(int64_t* OutTimeOfDay)
{
	int64_t TimeOfDay = KeQueryCurrentTime();
	return MmSafeCopy(OutTimeOfDay, &TimeOfDay, sizeof(int64_t), KeGetPreviousMode(), true);
}

BSTATUS OSSetTimeOfDay(int64_t* InTimeOfDay)
{
	// TODO: Permission checks.  Are you even allowed to do this?
	int64_t TimeOfDay = 0;
	BSTATUS Status = MmSafeCopy(&TimeOfDay, InTimeOfDay, sizeof(int64_t), KeGetPreviousMode(), false);
	if (FAILED(Status)) {
		return Status;
	}

	KeSetCurrentTime(TimeOfDay, true);
	return STATUS_SUCCESS;
}
