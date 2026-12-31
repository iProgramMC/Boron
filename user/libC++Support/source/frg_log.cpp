//
//  frg_log.cpp
//
//  Copyright (C) 2026 iProgramInCpp.
//  Created on 31/12/2026.
//
#include <boron.h>
#include <frg/macros.hpp>

extern "C" void frg_log(const char* String)
{
	DbgPrint("%s", String);
}

extern "C" void frg_panic(const char* String)
{
	DbgPrint("PANIC: %s", String);
	OSExitProcess(1);
}
