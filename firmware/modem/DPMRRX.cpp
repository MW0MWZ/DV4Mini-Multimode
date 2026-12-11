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

#include "Config.h"
#include "Globals.h"
#include "DPMRRX.h"
#include "Utils.h"

// The most bit errors in a sync word for it to count
const uint8_t MAX_FS1_BIT_ERRS       = 2U;   // 48 bits; 10 or more from any part of the preamble
const uint8_t MAX_FS2_BIT_START_ERRS = 0U;   // joining a call without its header
const uint8_t MAX_FS2_BIT_RUN_ERRS   = 3U;
const uint8_t MAX_FS3_BIT_ERRS       = 2U;   // FS2 and FS3 are 6 bits apart

// Payload frames without an FS2 before the call is taken as lost: FS2 is
// in every other frame, so this is three missed in a row.
const uint8_t MAX_LOST_FRAMES = 7U;

// After a header comes a payload frame or an end frame at once, or the
// header again behind a preamble (72 bits) by the time this many bits have
// gone by. If none of them does, the header was a message on its own.
const uint16_t POST_HEADER_BITS = DPMR_PREAMBLE_LENGTH_BYTES * 8U + DPMR_FS1_LENGTH_BITS + 8U;

// No FS2 or FS3 found in the window yet; the window has been decided
// (moving the frame to its sync puts it back inside the window)
const uint8_t NO_SYNC     = 0xFFU;
const uint8_t WINDOW_DONE = 0xFEU;

const uint8_t BIT_MASK_TABLE[] = {0x80U, 0x40U, 0x20U, 0x10U, 0x08U, 0x04U, 0x02U, 0x01U};

#define WRITE_BIT1(p,i,b) p[(i)>>3] = (b) ? (p[(i)>>3] | BIT_MASK_TABLE[(i)&7]) : (p[(i)>>3] & ~BIT_MASK_TABLE[(i)&7])

CDPMRRX::CDPMRRX() :
m_state(DPMRRXS_NONE),
m_bitBuffer(0x00U),
m_outBuffer(),
m_buffer(NULL),
m_bufferPtr(0U),
m_lostCount(0U),
m_fs2Slot(false),
m_synced(false),
m_postHeader(false),
m_bestErrs(NO_SYNC),
m_bestPtr(0U),
m_bestEnd(false)
{
  m_buffer = m_outBuffer + 1U;
}

void CDPMRRX::reset()
{
  m_state     = DPMRRXS_NONE;
  m_bitBuffer = 0x00U;
  m_bufferPtr = 0U;
  m_lostCount = 0U;
}

void CDPMRRX::databit(bool bit)
{
  m_bitBuffer <<= 1;
  if (bit)
    m_bitBuffer |= 0x01U;

  // A header can come at any time: the start of a call, the header again,
  // or the next call.
  if (m_state != DPMRRXS_HEADER && countBits64((m_bitBuffer & DPMR_FS1_BITS_MASK) ^ DPMR_FS1_BITS) <= MAX_FS1_BIT_ERRS) {
    DEBUG1("DPMRRX: header sync found");
    start(DPMRRXS_HEADER, DPMR_FS1_BYTES, DPMR_FS1_LENGTH_BITS);
    return;
  }

  uint32_t fs = uint32_t(m_bitBuffer) & DPMR_FS2_BITS_MASK;

  if (m_state == DPMRRXS_NONE) {
    // Joining a call after its header. Exactly, as Channel Code 3 is two
    // bits from FS2.
    if (countBits32(fs ^ DPMR_FS2_BITS) <= MAX_FS2_BIT_START_ERRS) {
      DEBUG1("DPMRRX: payload sync found in None");
      start(DPMRRXS_DATA, DPMR_FS2_BYTES, DPMR_FS2_LENGTH_BITS);
    }
    return;
  }

  WRITE_BIT1(m_buffer, m_bufferPtr, bit);
  m_bufferPtr++;

  switch (m_state) {
    case DPMRRXS_HEADER:
      if (m_bufferPtr == DPMR_HEADER_LENGTH_BITS) {
        m_outBuffer[0U] = 0x01U;
        writeFrame(DPMR_TYPE_HEADER, DPMR_HEADER_LENGTH_BYTES);

        ::memset(m_outBuffer, 0x00U, DPMR_DATA_LENGTH_BYTES + 3U);
        m_state      = DPMRRXS_DATA;
        m_bufferPtr  = 0U;
        m_fs2Slot    = true;
        m_synced     = false;
        m_postHeader = true;
        m_bestErrs   = NO_SYNC;
      }
      break;

    case DPMRRXS_DATA:
      // FS2 and FS3 are only looked for in frames 1 and 3 of a superframe,
      // as Channel Code 28 is one bit from FS3, and +-2 bits about where
      // they should be. The best match in the window counts, not the first:
      // FS2 two bits late is two bits from FS3, and FS3 two bits early is
      // two bits from FS2.
      if (m_fs2Slot && m_bestErrs != WINDOW_DONE && m_bufferPtr >= (DPMR_FS2_LENGTH_BITS - 2U) && m_bufferPtr <= (DPMR_FS2_LENGTH_BITS + 2U)) {
        // FS2 and FS3 are 6 bits apart, so at most one is near enough
        uint8_t errs = countBits32(fs ^ DPMR_FS3_BITS);
        bool end = errs <= MAX_FS3_BIT_ERRS;
        if (!end) {
          errs = countBits32(fs ^ DPMR_FS2_BITS);
          if (errs > MAX_FS2_BIT_RUN_ERRS)
            errs = NO_SYNC;
        }

        if (errs < m_bestErrs || (errs == m_bestErrs && m_bufferPtr == DPMR_FS2_LENGTH_BITS)) {
          m_bestErrs = errs;
          m_bestPtr  = m_bufferPtr;
          m_bestEnd  = end;
        }

        if (m_bufferPtr == (DPMR_FS2_LENGTH_BITS + 2U) && m_bestErrs != NO_SYNC) {
          // The bits since the sync word, to go after it
          uint8_t after = m_bufferPtr - m_bestPtr;

          if (m_bestEnd) {
            DEBUG1("DPMRRX: end sync found");
            start(DPMRRXS_END, DPMR_FS3_BYTES, DPMR_FS2_LENGTH_BITS);
          } else {
            if (after != 2U) {
              DEBUG2("DPMRRX: payload sync moved", 2 - int16_t(after));
            }
            for (uint8_t i = 0U; i < 3U; i++)
              m_buffer[i] = DPMR_FS2_BYTES[i];
            m_bufferPtr  = DPMR_FS2_LENGTH_BITS;
            m_lostCount  = MAX_LOST_FRAMES;
            m_synced     = true;
            m_postHeader = false;
          }

          for (uint8_t i = 0U; i < after; i++, m_bufferPtr++)
            WRITE_BIT1(m_buffer, m_bufferPtr, (m_bitBuffer >> (after - 1U - i)) & 0x01U);

          m_bestErrs = WINDOW_DONE;

          if (m_bestEnd)
            break;
        }
      }

      if (m_postHeader && m_bufferPtr == POST_HEADER_BITS) {
        DEBUG1("DPMRRX: header alone");
        lost();
        break;
      }

      if (m_bufferPtr == DPMR_DATA_LENGTH_BITS) {
        m_lostCount--;
        if (m_lostCount == 0U) {
          DEBUG1("DPMRRX: sync timed out, lost lock");
          lost();
          break;
        }

        m_outBuffer[0U] = m_synced ? 0x01U : 0x00U;
        writeFrame(DPMR_TYPE_DATA, DPMR_DATA_LENGTH_BYTES);

        ::memset(m_outBuffer, 0x00U, DPMR_DATA_LENGTH_BYTES + 3U);
        m_bufferPtr = 0U;
        m_fs2Slot   = !m_fs2Slot;
        m_synced    = false;
        m_bestErrs  = NO_SYNC;
      }
      break;

    case DPMRRXS_END:
      if (m_bufferPtr == DPMR_END_LENGTH_BITS) {
        m_outBuffer[0U] = 0x01U;
        writeFrame(DPMR_TYPE_EOT, DPMR_END_LENGTH_BYTES);
        io.setDecode(false);
        reset();
      }
      break;

    default:
      break;
  }
}

// A sync word has just been received: it starts a frame
void CDPMRRX::start(DPMRRX_STATE state, const uint8_t* sync, uint8_t bits)
{
  ::memset(m_outBuffer, 0x00U, DPMR_DATA_LENGTH_BYTES + 3U);
  for (uint8_t i = 0U; i < (bits / 8U); i++)
    m_buffer[i] = sync[i];

  m_state      = state;
  m_bufferPtr  = bits;
  m_lostCount  = MAX_LOST_FRAMES;
  m_fs2Slot    = true;
  m_synced     = true;
  m_postHeader = false;

  // Joining on FS2: it is the best in this frame's window
  m_bestErrs   = 0U;
  m_bestPtr    = bits;
  m_bestEnd    = false;

  io.setDecode(true);
}

void CDPMRRX::lost()
{
  io.setDecode(false);
  serial.writeDPMR(DPMR_TYPE_LOST, NULL, 0U);
  reset();
}

void CDPMRRX::writeFrame(uint8_t type, uint8_t length)
{
  // The serial layer appends the RSSI (MMDVM_HS SEND_RSSI_DATA layout)
  serial.writeDPMR(type, m_outBuffer, length + 1U);
}
