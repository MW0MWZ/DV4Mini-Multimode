/*
 *   Copyright (C) 2009-2018,2024 by Jonathan Naylor G4KLX
 *   Copyright (C) 2016,2017,2018 by Andy Uribe CA6JAU
 *   Copyright (C) 2026 by MW0MWZ (dPMR)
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
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#if !defined(DPMRDEFINES_H)
#define  DPMRDEFINES_H

// dPMR, ETSI TS 102 658. The physical layer is that of NXDN 4800 (4FSK,
// 2400 symbols/s, +/-1050 and +/-350 Hz), so the ADF7021 is set up as for
// NXDN and its bits are matched as NXDN's are.

// A header (message) frame: FS1, MI0, CC, MI1. On air a preamble of at
// least 72 bits goes before it, which is not passed to or from the host.
const unsigned int DPMR_HEADER_LENGTH_BITS  = 312U;
const unsigned int DPMR_HEADER_LENGTH_BYTES = DPMR_HEADER_LENGTH_BITS / 8U;

// A payload frame: FS2 (frames 1 and 3 of a superframe) or the Channel
// Code (frames 2 and 4), the CCH and four TCH.
const unsigned int DPMR_DATA_LENGTH_BITS    = 384U;
const unsigned int DPMR_DATA_LENGTH_BYTES   = DPMR_DATA_LENGTH_BITS / 8U;

// The end frame: FS3 and the END field.
const unsigned int DPMR_END_LENGTH_BITS     = 96U;
const unsigned int DPMR_END_LENGTH_BYTES    = DPMR_END_LENGTH_BITS / 8U;

const unsigned int DPMR_FS1_LENGTH_BITS     = 48U;
const unsigned int DPMR_FS2_LENGTH_BITS     = 24U;   // FS2 and FS3

const uint8_t  DPMR_FS1_BYTES[] = {0x57U, 0xFFU, 0x5FU, 0x75U, 0xD5U, 0x77U};
const uint8_t  DPMR_FS2_BYTES[] = {0x5FU, 0xF7U, 0x7DU};
const uint8_t  DPMR_FS3_BYTES[] = {0x7DU, 0xDFU, 0xF5U};

const uint64_t DPMR_FS1_BITS      = 0x000057FF5F75D577ULL;
const uint64_t DPMR_FS1_BITS_MASK = 0x0000FFFFFFFFFFFFULL;
const uint32_t DPMR_FS2_BITS      = 0x005FF77DU;
const uint32_t DPMR_FS3_BITS      = 0x007DDFF5U;
const uint32_t DPMR_FS2_BITS_MASK = 0x00FFFFFFU;

const uint8_t  DPMR_PREAMBLE_BYTE         = 0x5FU;   // +3 +3 -3 -3, clause 6.1.6
const uint8_t  DPMR_PREAMBLE_LENGTH_BYTES = 9U;      // 72 bits

// The frame types, which are also the offsets of their serial commands
// from MMDVM_DPMR_HEADER.
const uint8_t  DPMR_TYPE_HEADER = 0U;
const uint8_t  DPMR_TYPE_DATA   = 1U;
const uint8_t  DPMR_TYPE_LOST   = 2U;
const uint8_t  DPMR_TYPE_EOT    = 3U;

#endif
