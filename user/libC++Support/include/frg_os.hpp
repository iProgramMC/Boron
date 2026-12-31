//
//  frg_os.hpp
//
//  Copyright (C) 2026 iProgramInCpp.
//  Created on 31/12/2026.
//
#pragma once

// This header file is meant to provide common definitions used throughout Boron's userspace
// code.  Specifically, definitions for common data structures that use the system's allocator.

#include <frg/vector.hpp>
#include <frg/list.hpp>
#include <frg/stack.hpp>
#include <frg/std_compat.hpp>

namespace brn
{

template<typename T>
using vector = frg::vector<T, frg::stl_allocator>;

template<typename T>
using list = frg::list<T, frg::stl_allocator>;

template<typename T>
using stack = frg::stack<T, frg::stl_allocator>;

}
