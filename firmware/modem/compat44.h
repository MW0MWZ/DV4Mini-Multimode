/*
 * C++11 stand-ins for GCC 4.4.7 (AVR32).
 *
 *   Copyright (C) 2026 by MW0MWZ (DV4Mini-Multimode)
 *
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 */
/* GCC 4.4.7 (AVR32) lacks these C++11 keywords; the DVMEGA code only
 * uses them in forms these stand-ins cover (integral constants, null
 * pointers, alignment of a type). */
#define constexpr const
#define nullptr 0
#define alignas(T) __attribute__((aligned(__alignof__(T))))
