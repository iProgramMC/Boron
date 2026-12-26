/***
	The Boron Operating System
	Copyright (C) 2023 iProgramInCpp

Module name:
	hal/init.h

Abstract:
	This header file contains the definition for the
	HAL function pointer structure and miscellaneous
	HAL initialization details.

Author:
	iProgramInCpp - 27 October 2023
***/
#ifndef BORON_HAL_INIT_H
#define BORON_HAL_INIT_H

#include <main.h>

#define HAL_VFTABLE_LOADED (1 << 0)

// Function pointer definitions
typedef void(*PFHAL_END_OF_INTERRUPT)(int InterruptNumber);
typedef void(*PFHAL_REQUEST_INTERRUPT_IN_TICKS)(uint64_t Ticks);
typedef void(*PFHAL_REQUEST_IPI)(uint32_t LapicId, uint32_t Flags, int Vector);
typedef void(*PFHAL_INIT_SYSTEM_UP)(void);
typedef void(*PFHAL_INIT_SYSTEM_MP)(void);
typedef void(*PFHAL_DISPLAY_STRING)(const char* Message);
typedef void(*PFHAL_CRASH_SYSTEM)(const char* Message) NO_RETURN;
typedef bool(*PFHAL_USE_ONE_SHOT_INT_TIMER)(void);
typedef void(*PFHAL_PROCESSOR_CRASHED)(void);
typedef uint64_t(*PFHAL_GET_INT_TIMER_FREQUENCY)(void);
typedef uint64_t(*PFHAL_GET_TICK_COUNT)(void);
typedef uint64_t(*PFHAL_GET_TICK_FREQUENCY)(void);
typedef uint64_t(*PFHAL_GET_INT_TIMER_DELTA_TICKS)(void);
typedef void(*PFHAL_BEGIN_SHUTDOWN)(void);
typedef void(*PFHAL_PERFORM_POWEROFF)(bool Reboot) NO_RETURN;
typedef int64_t(*PFHAL_QUERY_REAL_TIME_CLOCK)(void);
typedef void(*PFHAL_SET_REAL_TIME_CLOCK)(int64_t Time);

#ifdef TARGET_AMD64
typedef void(*PFHAL_IOAPIC_SET_IRQ_REDIRECT)(uint8_t Vector, uint8_t Irq, uint32_t LapicId, bool Status);
#endif

#ifdef TARGET_I386
typedef void(*PFHAL_PIC_REGISTER_INTERRUPT)(uint8_t Vector, KIPL Ipl);
typedef void(*PFHAL_PIC_DEREGISTER_INTERRUPT)(uint8_t Vector, KIPL Ipl);
#endif

#ifdef TARGET_ARM
typedef int(*PFHAL_GET_MAXIMUM_INTERRUPT_COUNT)(void);
typedef void(*PFHAL_ON_UPDATE_IPL)(KIPL NewIpl, KIPL OldIpl);
typedef void(*PFHAL_VIC_REGISTER_INTERRUPT)(int Vector, KIPL Ipl);
typedef void(*PFHAL_VIC_DEREGISTER_INTERRUPT)(int Vector, KIPL Ipl);
typedef PKREGISTERS(*PFHAL_ON_INTERRUPT_REQUEST)(PKREGISTERS);
typedef PKREGISTERS(*PFHAL_ON_FAST_INTERRUPT_REQUEST)(PKREGISTERS);
typedef void(*PFHAL_SET_ENABLED_CLOCK_GATE)(int ClockGateId, bool Enabled);
typedef void(*PFHAL_REGISTER_GPIO_INTERRUPT)(int InterruptNumber, bool TriggerEdge, bool Level, bool FlipLevel);
typedef bool(*PFHAL_GET_PIN_STATE_GPIO)(int Port);
typedef void(*PFHAL_FSEL_GPIO)(int Port, int Bits);
typedef void(*PFHAL_ENABLE_GPIO_INTERRUPT)(int InterruptNumber);
typedef void(*PFHAL_DISABLE_GPIO_INTERRUPT)(int InterruptNumber);
typedef void(*PFHAL_SET_INPUT_PIN_GPIO)(int Port);
typedef void(*PFHAL_SET_OUTPUT_PIN_GPIO)(int Port, int Bit);
typedef int(*PFHAL_TRANSMIT_SPI)(int Port, const void* Buffer, size_t BufferSize, bool Block, int Unknown);
typedef int(*PFHAL_RECEIVE_SPI)(int Port, void* Buffer, size_t BufferSize, bool Block, bool DontTransmitJunk);
typedef int(*PFHAL_TRANSMIT_AND_RECEIVE_SPI)(int Port, const void* TxBuffer, size_t TxBufferLength, void* RxBuffer, size_t RxBufferLength, bool Block);
typedef void(*PFHAL_SET_BAUD_RATE_SPI)(int Port, int BaudRate, int WordSize, bool IsMaster, bool IsActiveLow, bool LastClockEdgeMissing);
#endif

#if defined TARGET_AMD64 || defined TARGET_I386
#include "pci.h"
#endif

#ifdef TARGET_I386
#define PIC_INTERRUPT_BASE   (0x20)
#endif

typedef struct
{
	uint64_t Flags;

	PFHAL_END_OF_INTERRUPT EndOfInterrupt;
	PFHAL_REQUEST_INTERRUPT_IN_TICKS RequestInterruptInTicks;
	PFHAL_REQUEST_IPI RequestIpi;
	PFHAL_INIT_SYSTEM_UP InitSystemUP;
	PFHAL_INIT_SYSTEM_MP InitSystemMP;
	PFHAL_DISPLAY_STRING DisplayString;
	PFHAL_CRASH_SYSTEM CrashSystem;
	PFHAL_USE_ONE_SHOT_INT_TIMER UseOneShotIntTimer;
	PFHAL_PROCESSOR_CRASHED ProcessorCrashed;
	PFHAL_GET_INT_TIMER_FREQUENCY GetIntTimerFrequency;
	PFHAL_GET_TICK_COUNT GetTickCount;
	PFHAL_GET_TICK_FREQUENCY GetTickFrequency;
	PFHAL_GET_INT_TIMER_DELTA_TICKS GetIntTimerDeltaTicks;
	PFHAL_BEGIN_SHUTDOWN BeginShutdown;
	PFHAL_PERFORM_POWEROFF PerformPoweroff;
	PFHAL_QUERY_REAL_TIME_CLOCK QueryRealTimeClock;
	PFHAL_SET_REAL_TIME_CLOCK SetRealTimeClock;

#ifdef TARGET_AMD64
	PFHAL_IOAPIC_SET_IRQ_REDIRECT IoApicSetIrqRedirect;
#endif
#ifdef TARGET_I386
	PFHAL_PIC_REGISTER_INTERRUPT PicRegisterInterrupt;
	PFHAL_PIC_DEREGISTER_INTERRUPT PicDeregisterInterrupt;
#endif
#if defined TARGET_AMD64 || defined TARGET_I386
	PFHAL_PCI_ENUMERATE PciEnumerate;
	PFHAL_PCI_CONFIG_READ_DWORD PciConfigReadDword;
	PFHAL_PCI_CONFIG_READ_WORD PciConfigReadWord;
	PFHAL_PCI_CONFIG_WRITE_DWORD PciConfigWriteDword;
	PFHAL_PCI_READ_DEVICE_IDENTIFIER PciReadDeviceIdentifier;
	PFHAL_PCI_READ_BAR PciReadBar;
	PFHAL_PCI_READ_BAR_ADDRESS PciReadBarAddress;
	PFHAL_PCI_READ_BAR_IO_ADDRESS PciReadBarIoAddress;
#endif
#ifdef TARGET_ARM
	PFHAL_GET_MAXIMUM_INTERRUPT_COUNT GetMaximumInterruptCount;
	PFHAL_ON_UPDATE_IPL OnUpdateIpl;
	PFHAL_VIC_REGISTER_INTERRUPT VicRegisterInterrupt;
	PFHAL_VIC_DEREGISTER_INTERRUPT VicDeregisterInterrupt;
	PFHAL_ON_INTERRUPT_REQUEST OnInterruptRequest;
	PFHAL_ON_FAST_INTERRUPT_REQUEST OnFastInterruptRequest;
	// APPLE HAL START
	PFHAL_SET_ENABLED_CLOCK_GATE SetEnabledClockGate;
	PFHAL_REGISTER_GPIO_INTERRUPT RegisterGpioInterrupt;
	PFHAL_GET_PIN_STATE_GPIO GetPinStateGpio;
	PFHAL_FSEL_GPIO FselGpio;
	PFHAL_ENABLE_GPIO_INTERRUPT EnableGpioInterrupt;
	PFHAL_DISABLE_GPIO_INTERRUPT DisableGpioInterrupt;
	PFHAL_SET_INPUT_PIN_GPIO SetInputPinGpio;
	PFHAL_SET_OUTPUT_PIN_GPIO SetOutputPinGpio;
	PFHAL_TRANSMIT_SPI TransmitSpi;
	PFHAL_RECEIVE_SPI ReceiveSpi;
	PFHAL_TRANSMIT_AND_RECEIVE_SPI TransmitAndReceiveSpi;
	PFHAL_SET_BAUD_RATE_SPI SetBaudRateSpi;
	// APPLE HAL END
#endif
}
HAL_VFTABLE, *PHAL_VFTABLE;

void HalInitializeTemporary();

#endif//BORON_HAL_INIT_H
