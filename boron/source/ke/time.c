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

static int64_t KiCalculateCurrentTime(
	int64_t StartTime,
	uint64_t StartTickCount,
	uint64_t CurrentTickCount,
	uint64_t TickFrequency
);

void KeSetCurrentTime(int64_t CurrentTime, bool UpdateRTC)
{
	KIPL Ipl;
	KeAcquireSpinLock(&KiTimeSpinLock, &Ipl);

	if (C_UPDATE_FROM_RTC_KEY == CurrentTime)
	{
		CurrentTime = HalQueryRealTimeClock() * 1000000LL;
	}

	CurrentTime -= CurrentTime % 1000000LL;

	uint64_t CurrentTickCount = HalGetTickCount();
	uint64_t TickFrequency = HalGetTickFrequency();

	int64_t TimeBeforeUpdate = 0;
	if (C_UPDATE_FROM_RTC_KEY == CurrentTime)
	{
		TimeBeforeUpdate = KiCalculateCurrentTime(
			KiStartingRealTime,
			KiStartingTickCount,
			CurrentTickCount,
			TickFrequency
		);

		// Keep the microseconds component, but update the seconds component.
		TimeBeforeUpdate %= 1000000LL;
	}

	KiStartingRealTime = CurrentTime + TimeBeforeUpdate;
	KiStartingTickCount = HalGetTickCount();

	if (UpdateRTC) {
		HalSetRealTimeClock(CurrentTime / 1000000LL);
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
	uint64_t CurrentTickCount = HalGetTickCount();
	uint64_t TickFrequency = HalGetTickFrequency();

	KeReleaseSpinLock(&KiTimeSpinLock, Ipl);

	return KiCalculateCurrentTime(
		StartTime,
		StartTickCount,
		CurrentTickCount,
		TickFrequency
	);
}

static int64_t KiCalculateCurrentTime(
	int64_t StartTime,
	uint64_t StartTickCount,
	uint64_t CurrentTickCount,
	uint64_t TickFrequency
)
{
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
		Difference = Difference * 1000000ULL / TickFrequency;
	}
	else if (Difference < 18446744073700000ULL)
	{
		// It's unlikely anyone will ever see this.
		DbgPrint(
			"KeQueryCurrentTime WARNING: Returning time with millisecond-level precision to "
			"avert an overflow.  Is our time synchronization thread even alive?"
		);
		Difference = Difference * 1000ULL / TickFrequency * 1000ULL;
	}
	else
	{
		// It's ESPECIALLY unlikely anyone will ever see THIS.
		DbgPrint(
			"KeQueryCurrentTime WARNING: Returning time with second-level precision to "
			"avert an overflow.  Is our time synchronization thread even alive?"
		);
		Difference = Difference / TickFrequency * 1000000ULL;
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
		DbgPrint("OSSetTimeOfDay: Cannot copy Time of Day value.");
		return Status;
	}

	if (C_UPDATE_FROM_RTC_KEY == TimeOfDay) {
		DbgPrint("OSSetTimeOfDay: Forbidden Time of Day value.");
		return STATUS_INVALID_PARAMETER;
	}

	KeSetCurrentTime(TimeOfDay, true);
	return STATUS_SUCCESS;
}
