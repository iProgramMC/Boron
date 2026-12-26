/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ha/init.c

Abstract:
	This module contains the two initialization functions
	(UP-init and MP-init) for the iPod touch 1G HAL.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 14 March 2026
***/
#include <ke.h>
#include <io.h>
#include <string.h>
#include "hali.h"
#include "pl192.h"
#include "clock.h"
#include "timer.h"
#include "gpio.h"
#include "crash.h"
#include "chipid.h"
#include "spi.h"
#include "i2c.h"
#include "pmu.h"

void HalEndOfInterrupt(int InterruptNumber);
void HalRequestIpi(uint32_t LapicId, uint32_t Flags, int Vector);
void HalInitSystemUP();
void HalInitSystemMP();
void HalDisplayString(const char* Message);
void HalInitCLCD();
void HalInitTerminal();

// Initialize the HAL on the BSP, for all processors.
HAL_API void HalInitSystemUP()
{
	HalInitChipId();
	HalInitCLCD();
	HalInitTerminal();
	HalInitPL192();
}

// Initialize the HAL separately for each processor.
// This function is run on ALL processors.
HAL_API void HalInitSystemMP()
{
	HalInitClock();
	HalInitTimer();
	HalInitGpio();
	HalInitSpi();
	HalInitI2C();
	HalInitPmu();
}

static const HAL_VFTABLE HalpVfTable =
{
	.EndOfInterrupt = HalEndOfInterrupt,
	.RequestInterruptInTicks = HalRequestInterruptInTicks,
	.RequestIpi = HalRequestIpi,
	.InitSystemUP = HalInitSystemUP,
	.InitSystemMP = HalInitSystemMP,
	.DisplayString = HalDisplayString,
	.CrashSystem = HalCrashSystem,
	.ProcessorCrashed = HalProcessorCrashed,
	.UseOneShotIntTimer = HalUseOneShotIntTimer,
	.GetIntTimerFrequency = HalGetIntTimerFrequency,
	.GetTickCount = HalGetTickCount,
	.GetTickFrequency = HalGetTickFrequency,
	.GetIntTimerDeltaTicks = HalGetIntTimerDeltaTicks,
	.QueryRealTimeClock = HalQueryRealTimeClock,
	.GetMaximumInterruptCount = HalGetMaximumInterruptCount,
	.OnUpdateIpl = HalOnUpdateIpl,
	.VicRegisterInterrupt = HalVicRegisterInterrupt,
	.VicDeregisterInterrupt = HalVicDeregisterInterrupt,
	.OnInterruptRequest = HalOnInterruptRequest,
	.OnFastInterruptRequest = HalOnFastInterruptRequest,
	.SetEnabledClockGate = HalSetEnabledClockGate,
	.RegisterGpioInterrupt = HalRegisterGpioInterrupt,
	.GetPinStateGpio = HalGetPinStateGpio,
	.FselGpio = HalFselGpio,
	.EnableGpioInterrupt = HalEnableGpioInterrupt,
	.DisableGpioInterrupt = HalDisableGpioInterrupt,
	.SetInputPinGpio = HalSetInputPinGpio,
	.SetOutputPinGpio = HalSetOutputPinGpio,
	.TransmitSpi = HalTransmitSpi,
	.ReceiveSpi = HalReceiveSpi,
	.TransmitAndReceiveSpi = HalTransmitAndReceiveSpi,
	.SetBaudRateSpi = HalSetBaudRateSpi,
	.Flags = HAL_VFTABLE_LOADED,
};

BSTATUS DriverEntry(UNUSED PDRIVER_OBJECT Object)
{
	const char* Model = KeLoaderParameterBlock.HardwareIdentifier;
	if (strcmp(Model, "m68ap") != 0 && strcmp(Model, "n45ap") != 0 && strcmp(Model, "n82ap") != 0)
	{
		DbgPrint("HalS5L8900: '%s' hardware cannot use this HAL.", Model);
		return STATUS_UNLOAD;
	}

	// Hook the HAL's functions.
	HalSetVftable(&HalpVfTable);

	// And return, that's all we need.
	return STATUS_SUCCESS;
}
