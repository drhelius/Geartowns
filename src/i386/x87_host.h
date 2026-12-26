/*
 * Geartowns - FM Towns Emulator
 * Copyright (C) 2026  Ignacio Sanchez

 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see http://www.gnu.org/licenses/
 *
 */

#ifndef X87_HOST_H
#define X87_HOST_H

#include "x87.h"

#if defined(X87_HOST_REGISTERS)

// Some MinGW runtimes don't set the MXCSR in fesetenv, so x86-64 sets it directly
#if defined(__x86_64__) || defined(_M_X64)

#include <xmmintrin.h>

typedef u32 X87_Host_Environment;

static const u32 k_x87_default_mxcsr = 0x1F80;

static inline bool SetX87HostEnvironment(X87_Host_Environment* previous)
{
    *previous = _mm_getcsr();
    _mm_setcsr(k_x87_default_mxcsr);
    return true;
}

static inline void RestoreX87HostEnvironment(const X87_Host_Environment* previous)
{
    _mm_setcsr(*previous);
}

#else

#include <fenv.h>

typedef fenv_t X87_Host_Environment;

static inline bool SetX87HostEnvironment(X87_Host_Environment* previous)
{
    return fegetenv(previous) == 0 && fesetenv(FE_DFL_ENV) == 0;
}

static inline void RestoreX87HostEnvironment(const X87_Host_Environment* previous)
{
    fesetenv(previous);
}

#endif

#endif

#endif /* X87_HOST_H */
