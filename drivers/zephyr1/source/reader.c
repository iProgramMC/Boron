/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	reader.c

Abstract:
	This module implements the reader thread for the
	zephyr1 multitouch controller.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 10 November 2026
***/
#include "z1.h"

static uint8_t TxPacket[1024];
static uint8_t RxPacket[1024];

#define MAX_FINGERS 16 // way more than the maximum

static bool LastPressedState[MAX_FINGERS];
static int LastX[MAX_FINGERS], LastY[MAX_FINGERS];

bool MtReadFrameLength(size_t* OutLength)
{
	uint8_t Tx[8], Rx[8];
	memset(Tx, MtCurNop, sizeof Tx);

	for (int Try = 0; Try < 4; Try++)
	{
		MtSpiTxRx(&MtReaderSpeed, Tx, sizeof Tx, Rx, sizeof Rx);
		if (Rx[0] != 0xAA)
		{
			// not sure why OpeniBoot does a udelay here
			//OSSleep(1);
			continue;
		}

		int TLen = (Rx[4] << 8) | Rx[5];
		int TLenCheckSum = (Rx[4] + Rx[5]) & 0xFFFF;
		int CheckSum = (Rx[6] << 8) | Rx[7];

		if (TLenCheckSum != CheckSum)
		{
			// ... or here
			continue;
		}

		if (TLen == 0) {
			// Declare it as a failure for now...
			// That seems to do the trick.
			continue;
		}

		*OutLength = TLen;
		return true;
	}

	return false;
}

void MtOnFinishProcessingFrame()
{
	if (MtCurNop == 0x64)
		MtCurNop = 0x65;
	else
		MtCurNop = 0x64;
}

void MtProcessFrame(uint8_t* Frame, size_t Length)
{
	MT_FRAME_HEADER FrameHeader;
	MT_FINGER_DATA FingerData;

	if (Length < sizeof FrameHeader)
	{
		DbgPrint("zephyr1: expected %zu bytes but got %zu bytes", sizeof FrameHeader, Length);
		return;
	}

	memcpy(&FrameHeader, Frame, sizeof FrameHeader);

	if (FrameHeader.Type != 0x44 && FrameHeader.Type != 0x43)
	{
		DbgPrint("zephyr1: unknown frame type 0x%02x", FrameHeader.Type);
		return;
	}

	DbgPrint("zephyr1: %d fingers, timestamp %u", FrameHeader.FingerCount, FrameHeader.Timestamp);

	bool FingersTouched[MAX_FINGERS];
	for (int i = 0; i < MAX_FINGERS; i++) {
		FingersTouched[i] = false;
	}

	uint8_t* FingerDataSrc = Frame + FrameHeader.HeaderLength;
	for (int i = 0; i < FrameHeader.FingerCount; i++)
	{
		memcpy(&FingerData, FingerDataSrc, sizeof FingerData);
		FingerDataSrc += FrameHeader.FingerDataLength;

		DbgPrint(
			"	finger #%d: event:%d x:%d y:%d vx:%d vy:%d r2:%d r3:%d a:%d r1:%d cd:%d",
			FingerData.Id,
			FingerData.Event,
			FingerData.X,
			FingerData.Y,
			FingerData.VelX,
			FingerData.VelY,
			FingerData.Radius2,
			FingerData.Radius3,
			FingerData.Angle,
			FingerData.Radius1,
			FingerData.ContactDensity
		);

		ASSERT(MtSensorWidth != 0 && MtSensorHeight != 0);
		FingersTouched[FingerData.Id] = true;
		LastPressedState[FingerData.Id] = true;

		int ActualX = FingerData.X * (int)32767 / (int)MtSensorWidth;
		int ActualY = (MtSensorHeight - FingerData.Y) * (int)32767 / (int)MtSensorHeight;

		IOCTL_POINTER_EVENT PointerEvent;
		PointerEvent.PointerId = FingerData.Id;
		PointerEvent.ButtonId = BUTTON_ID_PRIMARY;
		PointerEvent.Flags = POINTER_ABSOLUTE;
		PointerEvent.X = ActualX;
		PointerEvent.Y = ActualY;

		LastX[FingerData.Id] = ActualX;
		LastY[FingerData.Id] = ActualY;

		MtAddPointerEvent(&PointerEvent);
	}

	for (int i = 0; i < MAX_FINGERS; i++)
	{
		if (FingersTouched[i]) {
			// The finger was touched for this frame.
			continue;
		}

		if (!LastPressedState[i]) {
			// No need to send a release frame.
			continue;
		}

		IOCTL_POINTER_EVENT PointerEvent;
		PointerEvent.PointerId = FingerData.Id;
		PointerEvent.ButtonId = BUTTON_ID_PRIMARY;
		PointerEvent.Flags = POINTER_ABSOLUTE | POINTER_RELEASE;
		PointerEvent.X = LastX[i];
		PointerEvent.Y = LastY[i];
		MtAddPointerEvent(&PointerEvent);

		LastPressedState[i] = false;
	}
}

bool MtReadResultData(size_t Length)
{
	memset(TxPacket, 0x68, sizeof TxPacket);

	for (int Try = 0; Try < 4; Try++)
	{
		MtSpiTxRx(&MtReaderSpeed, TxPacket, Length, RxPacket, Length);

		if (RxPacket[0] != 0xAA) {
			continue;
		}

		int ReceivedCheckSum = (RxPacket[Length - 2] << 8) | RxPacket[Length - 1];
		int CheckSum = 0;
		for (size_t i = 1; i < Length - 2; i++) {
			CheckSum += RxPacket[i];
		}
		CheckSum &= 0xFFFF;

		if (CheckSum != ReceivedCheckSum) {
			continue;
		}

		return true;
	}

	return false;
}

// This is called after the multitouch fires an ATN interrupt, inside the
// MtDpcRoutine handler.
void MtReadMultitouchFrame()
{
	size_t FrameLength = 0;
	if (!MtReadFrameLength(&FrameLength)) {
		DbgPrint("zephyr1: Cannot read frame length.");
		return;
	}

	if (FrameLength == 0)
	{
		MtOnFinishProcessingFrame();
		return;
	}

	if (FrameLength > sizeof TxPacket)
		FrameLength = sizeof TxPacket;

	FrameLength += 1;

	if (!MtReadResultData(FrameLength)) {
		DbgPrint("zephyr1: Cannot read result data.");
		return;
	}

	MtProcessFrame(RxPacket + 1, FrameLength - 3);
	MtOnFinishProcessingFrame();
}

void MtRunMultitouch()
{
	while (true)
	{
		UNUSED bool Result;

		Result = MtCheckForEvents(true, 33);
		if (!Result)
		{
			DbgPrint("Sending fake frame");
			// send a fake frame with no fingers
			MT_FRAME_HEADER FrameHeader;
			memset(&FrameHeader, 0, sizeof(FrameHeader));

			FrameHeader.Type = 0x43;
			FrameHeader.FrameNum = 0;
			FrameHeader.HeaderLength = sizeof(FrameHeader);
			FrameHeader.FingerCount = 0;
			FrameHeader.FingerDataLength = 1;

			MtProcessFrame((uint8_t*) &FrameHeader, sizeof(FrameHeader));
			continue;
		}

		MtReadMultitouchFrame();
	}
}
