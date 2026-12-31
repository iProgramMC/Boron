//
//  os_mutex.cpp
//
//  Copyright (C) 2026 iProgramInCpp.
//  Created on 31/12/2026.
//
#include "os_mutex.hpp"

brn::os_mutex::os_mutex()
{
	BSTATUS Status = OSInitializeCriticalSection(&m_criticalSection);
	if (FAILED(Status))
	{
		DbgPrint("ERROR: failed to initialize critical section.");
		DbgPrint("Now would be a good time to start adding support for futexes.");

		m_bUseSpinLock = true;
	}
}

brn::os_mutex::~os_mutex()
{
	if (!m_bUseSpinLock)
	{
		OSDeleteCriticalSection(&m_criticalSection);
	}
}

void brn::os_mutex::lock()
{
	if (m_bUseSpinLock) {
		m_spinlock.lock();
		return;
	}

	OSEnterCriticalSection(&m_criticalSection);
}

void brn::os_mutex::unlock()
{
	if (m_bUseSpinLock) {
		m_spinlock.unlock();
		return;
	}

	OSEnterCriticalSection(&m_criticalSection);
}
