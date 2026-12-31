/*
 * RF profile calculation interface.
 *
 *   Copyright (C) 2026 by Mike WG5EEK (DVMEGA-Multimode)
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
#pragma once
#include <stdint.h>
// Offline RF register calculation only; no hardware access.
// HR3.26 stock disassembly suggests UHF PFD=14.7456 MHz, RF output divider=7.3728 MHz (RF divide by 2).
bool uhfReg0(uint32_t hz, bool rx, uint32_t& word);
// True on a 2 m DV4mini, false on a 70 cm one (board.cpp -> radio_band_vhf).
bool boardBandVhf();
