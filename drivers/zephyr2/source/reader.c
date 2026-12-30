/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	reader.c

Abstract:
	This module implements the reader thread for the
	zephyr2 multitouch controller.

Licensing:
	Because this driver borrows significantly from OpeniBoot, this driver's
	source code is licensed separately under the GNU General Public License
	version 3.0.  You should have received a copy of the GNU General Public
	License along with this source code file, which is available at the
	`drivers/LICENSE.ARM` path.  Otherwise, view the web page containing the
	license at https://gnu.org/licenses/gpl.html.

Author:
	iProgramInCpp - 27 October 2026
	iProgramInCpp - 30 December 2026
***/
#include "z2.h"

static uint8_t TxPacket[512];
static uint8_t RxPacket[512];

#define MAX_FINGERS 16 // way more than the maximum

static bool LastPressedState[MAX_FINGERS];
static int LastX[MAX_FINGERS], LastY[MAX_FINGERS];

bool MtReadFrameLength(size_t* OutLength)
{
	uint8_t Tx[16], Rx[16];
	memset(Tx, 0, sizeof Tx);

	if (MtFlipNop)
		Tx[0] = 0xeb; // frame read alt
	else
		Tx[0] = 0xea; // frame read

	Tx[1] = MtCurNop;
	Tx[2] = 0; // don't read yet

	uint16_t Checksum = MtChecksum(Tx, 0, 14);
	Tx[14] = Checksum & 0xFF;
	Tx[15] = (Checksum >> 8) & 0xFF;

	MtSpiTxRx(&MtNormalSpeed, Tx, sizeof Tx, Rx, sizeof Rx);

	Checksum = MtChecksum(Rx, 0, 14);
	uint16_t RecvChecksum = Rx[14] | (Rx[15] << 8);

	if (RecvChecksum != Checksum)
	{
		// not sure why OpeniBoot does a udelay here
		return false;
	}

	*OutLength = Rx[1] | (Rx[2] << 8);
	return true;
}

void MtOnFinishProcessingFrame()
{
	if (MtFlipNop)
	{
		if (MtCurNop == 1)
			MtCurNop = 2;
		else
			MtCurNop = 1;
	}
}

void MtProcessFrame(uint8_t* Frame, size_t Length)
{
	MT_FRAME_HEADER FrameHeader;
	MT_FINGER_DATA FingerData;

	if (Length < sizeof FrameHeader)
	{
		DbgPrint("zephyr2: expected %zu bytes but got %zu bytes", sizeof FrameHeader, Length);
		return;
	}

	memcpy(&FrameHeader, Frame, sizeof FrameHeader);

	if (FrameHeader.Type != 0x44 && FrameHeader.Type != 0x43)
	{
		LogMsg("zephyr2: unknown frame type 0x%02x", FrameHeader.Type);
		return;
	}

	DbgPrint("zephyr2: %d fingers, timestamp %u", FrameHeader.FingerCount, FrameHeader.Timestamp);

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

		if (FingerData.Id >= MAX_FINGERS) {
			DbgPrint("Skipping finger %d", FingerData.Id);
			continue;
		}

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

// This is called after the multitouch fires an ATN interrupt, inside the
// MtDpcRoutine handler.
void MtReadMultitouchFrame()
{
	size_t FrameLength = 0;
	if (!MtReadFrameLength(&FrameLength)) {
		DbgPrint("zephyr2: Cannot read frame length.");
		return;
	}

	if (FrameLength == 0)
	{
		MtOnFinishProcessingFrame();
		return;
	}

	if (FrameLength > sizeof TxPacket)
		FrameLength = sizeof TxPacket;

	FrameLength += 5;

	memset(TxPacket, 0, FrameLength);

	TxPacket[0] = MtFlipNop ? 0xeb : 0xea;
	TxPacket[1] = MtCurNop;
	TxPacket[2] = 1; // do read now

	uint16_t Checksum = MtChecksum(TxPacket, 0, 14);
	TxPacket[FrameLength - 2] = Checksum & 0xFF;
	TxPacket[FrameLength - 1] = (Checksum >> 8) & 0xFF;

	MtSpiTxRx(&MtNormalSpeed, TxPacket, FrameLength, RxPacket, FrameLength);

	if (RxPacket[0] != 0xea && !(RxPacket[0] != 0xeb && MtFlipNop))
	{
		DbgPrint("zephyr2: Frame header is wrong (received 0x%2x)", RxPacket[0]);
		return;
	}

	uint32_t Sum = 0;
	for (int i = 0; i < 5; i++)
		Sum += RxPacket[i];

	if ((Sum & 0xFF) != 0)
	{
		DbgPrint("zephyr2: LSB of first 5 bytes summed is not zero, it's 0x%02x", Sum & 0xFF);
		return;
	}

	uint32_t PacketLen = RxPacket[2] | (RxPacket[3] << 8);
	if (PacketLen <= 2)
	{
		DbgPrint("zephyr2: Got short packet");
		MtOnFinishProcessingFrame();
		return;
	}

	uint16_t CheckSum = MtChecksum(RxPacket, 5, 5 + PacketLen - 2);
	uint16_t RecvCheckSum = RxPacket[FrameLength - 2] | (RxPacket[FrameLength - 1] << 8);
	if (CheckSum != RecvCheckSum)
	{
		DbgPrint("zephyr2: bad checksum, received 0x%04x but got 0x%04x", RecvCheckSum, CheckSum);
		;//return;
	}

	MtProcessFrame(RxPacket + 5, PacketLen - 2);
	MtOnFinishProcessingFrame();
}

void MtRunMultitouch()
{
	while (true)
	{
		UNUSED bool Result;

		Result = MtCheckForEvents(true, MtEmulatorMode ? 60 : 33);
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
