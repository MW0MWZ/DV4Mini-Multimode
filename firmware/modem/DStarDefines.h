/*
 *   Copyright (C) 2009-2015 by Jonathan Naylor G4KLX
 *   Copyright (C) 2026 by Mike WG5EEK (changes for DVMEGA-Multimode)
 *   Copyright (C) 2026 by MW0MWZ (changes for DV4Mini-Multimode)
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

#if !defined(DSTARDEFINES_H)
#define  DSTARDEFINES_H

const unsigned int DSTAR_HEADER_LENGTH_BYTES = 41U;
const unsigned int DSTAR_HEADER_LENGTH_BITS  = DSTAR_HEADER_LENGTH_BYTES * 8U;

const unsigned int DSTAR_FEC_SECTION_LENGTH_BYTES = 83U;
const unsigned int DSTAR_FEC_SECTION_LENGTH_BITS  = 660U;

// Read columns down the 660-bit interleaving matrix. The first 12
// columns are 28 bits long and the remaining 12 are 27 bits long.
class DStarHeaderInterleaver {
public:
  DStarHeaderInterleaver() : m_position(0U), m_column(0U), m_row(0U) {}
  uint16_t next()
  {
    const uint16_t bit = m_position;
    m_position += m_column < 12U ? 28U : 27U;
    if (++m_column == 24U) {
      m_column = 0U;
      m_position = ++m_row;
    }
    return bit;
  }

private:
  uint16_t m_position;
  uint8_t m_column;
  uint8_t m_row;
};

const unsigned int DSTAR_DATA_LENGTH_BYTES = 12U;
const unsigned int DSTAR_DATA_LENGTH_BITS  = DSTAR_DATA_LENGTH_BYTES * 8U;

const uint8_t      DSTAR_EOT_BYTES[] = {0x55, 0x55, 0x55, 0x55, 0xC8, 0x7A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
const unsigned int DSTAR_EOT_LENGTH_BYTES = 6U;
const unsigned int DSTAR_EOT_LENGTH_BITS  = DSTAR_EOT_LENGTH_BYTES * 8U;

const uint8_t      DSTAR_DATA_SYNC_LENGTH_BYTES = 3U;
const uint8_t      DSTAR_DATA_SYNC_LENGTH_BITS  = DSTAR_DATA_SYNC_LENGTH_BYTES * 8U;

const uint8_t      DSTAR_DATA_SYNC_BYTES[] = {0x9E, 0x8D, 0x32, 0x88, 0x26, 0x1A, 0x3F, 0x61, 0xE8, 0x55, 0x2D, 0x16};

const uint8_t      DSTAR_SLOW_DATA_TYPE_TEXT   = 0x40U;
const uint8_t      DSTAR_SLOW_DATA_TYPE_HEADER = 0x50U;

const uint8_t      DSTAR_SCRAMBLER_BYTES[] = {0x70U, 0x4FU, 0x93U};

#endif
