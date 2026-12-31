//
//  os_mutex.hpp
//
//  Copyright (C) 2026 iProgramInCpp.
//  Created on 31/12/2026.
//
#pragma once

#include <boron.h>
#include <frg/spinlock.hpp>

namespace brn
{
class os_mutex
{
public:
	os_mutex();
	~os_mutex();
	void lock();
	void unlock();

private:
	OS_CRITICAL_SECTION m_criticalSection;

	// TODO: implement futexes and make OS_CRITICAL_SECTION init infallible
	bool m_bUseSpinLock = false;
	frg::simple_spinlock m_spinlock;
};
}
