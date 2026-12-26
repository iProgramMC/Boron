/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	ha/pmu.h

Abstract:
	This header defines PMU-related definitions.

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
#pragma once

#define PMU_GPIO_CHARGER_IDENTIFY_DN_IPHONE 0x1404
#define PMU_GPIO_CHARGER_IDENTIFY_DP_IPHONE 0x1405
#define PMU_GPIO_CHARGER_IDENTIFY_DN_IPOD 0x1603
#define PMU_GPIO_CHARGER_IDENTIFY_DP_IPOD 0x1604

#define PMU_GPIO_CHARGER_USB_SUSPEND  0x1704
#define PMU_GPIO_CHARGER_SUSPEND      0x1706
#define PMU_GPIO_CHARGER_SHUTDOWN     0x1707
#define PMU_GPIO_CHARGER_USB_500_1000 0x1705
#define PMU_GPIO_CHARGER_USB_1000     0x704

#define PMU_SETADDR 0xE6
#define PMU_GETADDR 0xE7

#define PMU_OOCSHDWN 0xC
#define PMU_GPIOCTL 0x13
#define PMU_GPIO1CFG 0x14
#define PMU_ADCC3 0x52
#define PMU_ADCC2 0x53
#define PMU_ADCC1 0x54
#define PMU_ADCS3 0x57
#define PMU_ADCS1 0x55
#define PMU_MBCS1 0x4B
#define PMU_RTCSC 0x59
#define PMU_RTCMN 0x5A
#define PMU_RTCHR 0x5B
#define PMU_RTCWD 0x5C
#define PMU_RTCDT 0x5D
#define PMU_RTCMT 0x5E
#define PMU_RTCYR 0x5F
#define PMU_RTCOFF 0x6B

typedef union {
	uint8_t Data[7];
	struct {
		uint8_t Seconds;
		uint8_t Minutes;
		uint8_t Hours;
		uint8_t WeekDay;
		uint8_t Day;
		uint8_t Month;
		uint8_t Year;
	}
	PACKED;
}
RTC_DATA, *PRTC_DATA;

#define PMU_RTCSC_MASK 0x7F
#define PMU_RTCMN_MASK 0x7F
#define PMU_RTCHR_MASK 0x3F
#define PMU_RTCWD_MASK 0x07
#define PMU_RTCDT_MASK 0x3F
#define PMU_RTCMT_MASK 0x1F
#define PMU_RTCYR_MASK 0xFF

#define PMU_OOCSHDWN_GOSTBY (1 << 0)

#define PMU_MBCS1_ADAPTPRES (1 << 2)
#define PMU_MBCS1_USBOK (1 << 0)

#define PMU_ADCC1_ADCINMUX_SHIFT 4
#define PMU_ADCC1_ADCINMUX_MASK 0xF
#define PMU_ADCC1_ADC_AV_SHIFT 2
#define PMU_ADCC1_ADCSTART 0x1
#define PMU_ADCC1_ADCRES 0x2

#define PMU_ADCC1_ADC_AV_1 0x0
#define PMU_ADCC1_ADC_AV_4 0x1
#define PMU_ADCC1_ADC_AV_8 0x2
#define PMU_ADCC1_ADC_AV_16 0x3

#define PMU_ADCC1_ADCINMUX_BATSNS_DIV 0x0
#define PMU_ADCC1_ADCINMUX_BATSNS_SUB 0x1
#define PMU_ADCC1_ADCINMUX_ADCIN2_DIV 0x2
#define PMU_ADCC1_ADCINMUX_ADCIN2_SUB 0x3
#define PMU_ADCC1_ADCINMUX_BATTEMP 0x6
#define PMU_ADCC1_ADCINMUX_ADCIN1 0x7

void HalInitPmu();

int64_t HalQueryRealTimeClock(void);
