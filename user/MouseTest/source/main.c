#include <boron.h>
#include <cg/context.h>
#include <cg/color.h>
#include <cg/prims.h>

const char* FramebufferName = "/Devices/FrameBuffer0";

#if defined TARGET_I386 || defined TARGET_AMD64
const char* MouseName = "/Devices/I8042PrtMouse";
#elif defined TARGET_ARM
const char* MouseName = "/Devices/ZephyrMultitouch";
#else
const char* MouseName = NULL;
#endif

PGRAPHICS_CONTEXT GraphicsContext;
HANDLE MouseHandle;

BSTATUS UseFramebuffer(const char* FramebufferPath)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;
	Attributes.ObjectName = FramebufferPath;
	Attributes.ObjectNameLength = strlen(FramebufferPath);
	Attributes.OpenFlags = OB_OPEN_OBJECT_NAMESPACE;
	Attributes.RootDirectory = HANDLE_NONE;

	HANDLE FramebufferHandle;
	Status = OSOpenFile(&FramebufferHandle, &Attributes);
	if (FAILED(Status))
	{
		DbgPrint("ERROR: Couldn't open framebuffer '%s'. %s (%d)", FramebufferPath, RtlGetStatusString(Status), Status);
		return Status;
	}

	IOCTL_FRAMEBUFFER_INFO FbInfo;
	Status = OSDeviceIoControl(
		FramebufferHandle,
		IOCTL_FRAMEBUFFER_GET_INFO,
		NULL,
		0,
		&FbInfo,
		sizeof FbInfo
	);
	if (FAILED(Status))
	{
		DbgPrint("ERROR: Failed to get framebuffer info from %s. %s (%d)", FramebufferPath, RtlGetStatusString(Status), Status);
		OSClose(FramebufferHandle);
		return Status;
	}

	void* FbAddress = NULL;
	size_t Size = FbInfo.Pitch * FbInfo.Height;
	Status = OSMapViewOfObject(
		CURRENT_PROCESS_HANDLE,
		FramebufferHandle,
		&FbAddress,
		Size,
		MEM_COMMIT,
		0,
		PAGE_READ | PAGE_WRITE
	);

	if (FAILED(Status))
	{
		DbgPrint("Size: %zu", Size);
		DbgPrint("ERROR: Failed to map %s. %s (%d)", FramebufferPath, RtlGetStatusString(Status), Status);
		OSClose(FramebufferHandle);
		return Status;
	}

	GraphicsContext = CGCreateContextFromBuffer(
		FbAddress,
		(int) FbInfo.Width,
		(int) FbInfo.Height,
		FbInfo.Pitch,
		FbInfo.Bpp,
		FbInfo.ColorFormat
	);

	if (!GraphicsContext)
	{
		DbgPrint("ERROR: Failed to create graphics context %s.", FramebufferPath);
		OSClose(FramebufferHandle);
		return Status;
	}

	// don't need the handle to the file anymore, since we mapped it
	OSClose(FramebufferHandle);
	return STATUS_SUCCESS;
}

BSTATUS UseMouse(const char* MouseName)
{
	BSTATUS Status;
	OBJECT_ATTRIBUTES Attributes;
	Attributes.ObjectName = MouseName;
	Attributes.ObjectNameLength = strlen(MouseName);
	Attributes.OpenFlags = OB_OPEN_OBJECT_NAMESPACE;
	Attributes.RootDirectory = HANDLE_NONE;

	Status = OSOpenFile(&MouseHandle, &Attributes);
	if (FAILED(Status))
	{
		DbgPrint("ERROR: Couldn't open keyboard '%s'. %s (%d)", MouseName, RtlGetStatusString(Status), Status);
		return Status;
	}

	return Status;
}

void Usage()
{
	OSFPrintf(FILE_STANDARD_ERROR, "MouseTest - help");
	OSFPrintf(FILE_STANDARD_ERROR, "	--framebuffer [fileName]: The frame buffer device path");
	OSFPrintf(FILE_STANDARD_ERROR, "	--mouse [fileName]:       The mouse device path");
}

int main(int ArgumentCount, char** ArgumentArray)
{
	BSTATUS Status;

	for (int i = 1; i < ArgumentCount; i++)
	{
		if (strcmp(ArgumentArray[i], "--help") == 0) {
			Usage();
			return 0;
		}
		if (strcmp(ArgumentArray[i], "--framebuffer") == 0)
			FramebufferName = ArgumentArray[i + 1];
		if (strcmp(ArgumentArray[i], "--mouse") == 0)
			MouseName = ArgumentArray[i + 1];
	}

	if (!FramebufferName)
	{
		OSFPrintf(FILE_STANDARD_ERROR, "ERROR: No framebuffer specified.");
		Usage();
		return 1;
	}

	if (!MouseName)
	{
		OSFPrintf(FILE_STANDARD_ERROR, "ERROR: No mouse specified.");
		Usage();
		return 1;
	}

	Status = UseFramebuffer(FramebufferName);
	if (FAILED(Status))
	{
		OSFPrintf(FILE_STANDARD_ERROR, "ERROR: Frame buffer '%s' couldn't be used. %s", FramebufferName, RtlGetStatusString(Status));
		return 1;
	}

	Status = UseMouse(MouseName);
	if (FAILED(Status))
	{
		OSFPrintf(FILE_STANDARD_ERROR, "ERROR: Mouse '%s' couldn't be used. %s", MouseName, RtlGetStatusString(Status));
		return 1;
	}

	bool LMBState = false, RMBState = false;
	int CursorX = GraphicsContext->Width / 2, CursorY = GraphicsContext->Height / 2;

	uint32_t CurrentColor = 0;

	while (true)
	{
		IOCTL_POINTER_EVENT PointerEvent;

		IO_STATUS_BLOCK IoStatusBlock;
		Status = OSReadFile(
			&IoStatusBlock,
			MouseHandle,
			0,   // FileOffset
			&PointerEvent,
			sizeof(PointerEvent),
			0    // ReadFlags
		);

		if (FAILED(Status))
		{
			OSFPrintf(FILE_STANDARD_ERROR, "ERROR: Can't read from mouse: %s", RtlGetStatusString(Status));
			return 1;
		}

		/*DbgPrint(
			"Received Pointer Event  PID: %d  BID: %d  FLAGS: %02x  X: %d  Y: %d",
			PointerEvent.PointerId,
			PointerEvent.ButtonId,
			PointerEvent.Flags,
			PointerEvent.X,
			PointerEvent.Y
		);*/

		// Pointer event received.
		if (PointerEvent.ButtonId == BUTTON_ID_PRIMARY) {
			LMBState = ~PointerEvent.Flags & POINTER_RELEASE;
		}
		if (PointerEvent.ButtonId == BUTTON_ID_SECONDARY) {
			RMBState = ~PointerEvent.Flags & POINTER_RELEASE;
		}

		if (PointerEvent.Flags & POINTER_ABSOLUTE) {
			CursorX = GraphicsContext->Width * PointerEvent.X / 32767;
			CursorY = GraphicsContext->Height * PointerEvent.Y / 32767;
		}
		else {
			CursorX += PointerEvent.X;
			CursorY += PointerEvent.Y;
		}

		uint32_t TargetColor = (CurrentColor++);

		if (LMBState) TargetColor |= 0xFF0000;
		if (RMBState) TargetColor |= 0x00FF00;

		// Draw a rectangle of a specific color to show that the cursor's there.  Won't do anything
		// more complex, that's the window manager's job.
		CGFillRectangle(
			GraphicsContext,
			TargetColor,
			CursorX - 10, // X
			CursorY - 10, // Y
			20,  // Width
			20   // Height
		);
		CGDrawRectangle(
			GraphicsContext,
			0xFFFFFF,
			CursorX - 10, // X
			CursorY - 10, // Y
			20,  // Width
			20   // Height
		);
	}

	return 0;
}
