/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ha/pmu.c

Abstract:
	This module contains the implementation of the PMU
	driver for the S5L8900 platform.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 26 December 2026
***/
#include "hali.h"
#include <mm.h>
#include <string.h>
#include <ps.h>
#include <rtl/time.h>
#include "gpio.h"
#include "i2c.h"
#include "clock.h"
#include "pmu.h"

// N.B. Seems like OpeniBoot uses the same value for both DN and DP?
// If the code doesn't work as-is, define this.
//#define OPENIBOOT_QUIRK

static int HalPmuI2cBus;

static int HalPmuGpioChargerIdentifyDN;
static int HalPmuGpioChargerIdentifyDP;

#ifdef OPENIBOOT_QUIRK
#define HalPmuGpioChargerIdentifyDP HalPmuGpioChargerIdentifyDN
#endif

static int HalPmuWriteReg(uint8_t Reg, uint8_t Data, bool Verify)
{
	uint8_t Command[2];
	Command[0] = Reg;
	Command[1] = Data;

	if (FAILED(HalI2CSend(HalPmuI2cBus, PMU_SETADDR, Command, sizeof(Command)))) {
		return -1;
	}

	if (!Verify) {
		return 0;
	}

	uint8_t Data2 = 0;
	if (FAILED(HalI2CReceive(HalPmuI2cBus, PMU_GETADDR, &Reg, 1, &Data2, 1))) {
		return -1;
	}

	if (Data2 == Data) {
		return 0;
	} else {
		return -1;
	}
}

static int HalPmuReadReg(uint8_t Reg, uint8_t* OutData)
{
	if (FAILED(HalI2CReceive(HalPmuI2cBus, PMU_GETADDR, &Reg, 1, OutData, 1))) {
		return -1;
	}
	return 0;
}

static int HalPmuReadRegs(uint8_t Reg, uint8_t* OutData, size_t ReadCount)
{
	if (FAILED(HalI2CReceive(HalPmuI2cBus, PMU_GETADDR, &Reg, 1, OutData, ReadCount))) {
		return -1;
	}
	return 0;
}

static int HalPmuWriteRegs(uint8_t* Regs, uint8_t* Datas, size_t Count)
{
	int Result = 0;
	for (size_t i = 0; i < Count; i++)
	{
		if (HalPmuWriteReg(Regs[i], Datas[i], true) < 0) {
			Result = -1;
		}
	}
	return Result;
}

static int HalPmuQueryAdc(int Flags)
{
	Flags |= PMU_ADCC1_ADCSTART;
	Flags |= PMU_ADCC1_ADC_AV_16 << PMU_ADCC1_ADC_AV_SHIFT;
	Flags |= PMU_ADCC1_ADCINMUX_BATSNS_DIV << PMU_ADCC1_ADCINMUX_SHIFT;

	HalPmuWriteReg(PMU_ADCC3, 0, false);
	HalPmuWriteReg(PMU_ADCC3, 0, false);
	OSSleep(1); // udelay(30)
	HalPmuWriteReg(PMU_ADCC2, 0, false);
	HalPmuWriteReg(PMU_ADCC1, Flags, false);
	OSSleep(30); // udelay(30000)

	uint8_t Lower, Upper;
	HalPmuReadReg(PMU_ADCS3, &Lower);
	if (~Lower & 0x80) {
		DbgPrint("Lower is %d", Lower);
		return -1;
	}

	HalPmuReadReg(PMU_ADCS1, &Upper);
	return ((Upper << 2) | (Lower & 0x3)) * 6000 / 1023;
}

static uint8_t HalBcdToDec(uint8_t Bcd)
{
	return (Bcd >> 4) * 10 + (Bcd & 0xF);
}

// BTW, I'm not sure why the PMU is responsible for the real-time clock.
// I guess the PMU is the only piece of hardware that's actually running
// all the time, regardless of the rest of the device's power state?
int64_t HalQueryRealTimeClock(void)
{
	RTC_DATA Data;
	RTC_DATA Data2;

	HalPmuReadRegs(PMU_RTCSC, Data.Data, sizeof Data);
	do
	{
		memcpy(&Data2, &Data, sizeof Data);
		HalPmuReadRegs(PMU_RTCSC, Data.Data, sizeof Data);
	}
	while (memcmp(&Data, &Data2, sizeof Data) != 0);

	int32_t OffsetSeconds = 0;
	HalPmuReadRegs(PMU_RTCOFF, (void*) &OffsetSeconds, sizeof OffsetSeconds);

	TIME_FIELDS TimeFields;
	TimeFields.Microseconds = 0;
	TimeFields.Seconds = HalBcdToDec(Data.Seconds & PMU_RTCSC_MASK);
	TimeFields.Minutes = HalBcdToDec(Data.Minutes & PMU_RTCMN_MASK);
	TimeFields.Hours   = HalBcdToDec(Data.Hours   & PMU_RTCHR_MASK);
	TimeFields.Day     = HalBcdToDec(Data.Day     & PMU_RTCDT_MASK);
	TimeFields.Month   = HalBcdToDec(Data.Month   & PMU_RTCMT_MASK);
	TimeFields.Year    = HalBcdToDec(Data.Year    & PMU_RTCYR_MASK);

	TimeFields.Year += 2000;

	int64_t Time = 0;
	bool Result = RtlTimeFieldsToTime(&TimeFields, &Time);
	if (!Result) {
		LogMsg("RTC: Warning, time is unrepresentable.  Using default.");
	}

	// Drop the microseconds component because HalQueryRealTimeClock is supposed to return
	// a value that DOESN'T measure time in microseconds, but rather in seconds.
	Time /= 1000000LL;

	// Don't forget to add the offset before returning.
	Time += OffsetSeconds;

	// Print the time since Unix epoch for giggles.
	LogMsg("Time since 1970: %lld seconds", Time + 946684800);

	return Time;
}

#ifdef OPENIBOOT_QUIRK
#undef HalPmuGpioChargerIdentifyDP
#endif

void HalPmuCreateTestThread();

void HalInitPmu()
{
	const char* Model = KeLoaderParameterBlock.HardwareIdentifier;

	if (strcmp(Model, "n45ap") == 0) {
		HalPmuI2cBus = 1;
		HalPmuGpioChargerIdentifyDN = PMU_GPIO_CHARGER_IDENTIFY_DN_IPOD;
		HalPmuGpioChargerIdentifyDP = PMU_GPIO_CHARGER_IDENTIFY_DP_IPOD;
	}
	else {
		HalPmuI2cBus = 0;
		HalPmuGpioChargerIdentifyDN = PMU_GPIO_CHARGER_IDENTIFY_DN_IPHONE;
		HalPmuGpioChargerIdentifyDP = PMU_GPIO_CHARGER_IDENTIFY_DP_IPHONE;
	}

	//HalPmuCreateTestThread();
}

NO_RETURN
void HalPmuTest(UNUSED void* Context)
{
	LogMsg("Sleeping...");
	OSSleep(1000);

	LogMsg("Polling for battery voltage...");
	LogMsg("Battery Voltage: %d mV", HalPmuQueryAdc(0));

	KeTerminateThread(1);
}

KTHREAD TestThread;
static uint8_t TestStack[PAGE_SIZE*2];

void HalPmuCreateTestThread()
{
	KeInitializeThread2(&TestThread, TestStack, sizeof TestStack, HalPmuTest, NULL, KeGetSystemProcess());
	KeReadyThread(&TestThread);
}
