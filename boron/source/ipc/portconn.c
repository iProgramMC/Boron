/***
	The Boron Operating System
	Copyright (C) 2026 iProgramInCpp

Module name:
	portconn.c

Abstract:
	This module implements the local IPC port connection object.

Author:
	iProgramInCpp - 17 June 2026
***/
#include "ipci.h"

OBJECT_TYPE_INFO IpcConnectionObjectTypeInfo =
{
	.NonPagedPool = false,
	.MaintainHandleCount = false,
};
