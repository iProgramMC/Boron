/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	portobj.c

Abstract:
	This module implements the local IPC port object.

Author:
	iProgramInCpp - 17 June 2026
***/
#include "ipci.h"

OBJECT_TYPE_INFO IpcPortObjectTypeInfo =
{
	.NonPagedPool = false,
	.MaintainHandleCount = true,
	.Delete = IpcDeletePort,
	.Close = IpcClosePort,
};
