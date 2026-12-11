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
#include "DPMRTX.h"

#include "DPMRDefines.h"

// Each frame is queued as its length and then its bytes; the longest is a
// payload frame, or a header with its preamble. RAM is short on the
// STM32F103, so the queue holds 8 frames (640 ms).
const uint16_t MAX_QUEUED_FRAME = DPMR_DATA_LENGTH_BYTES + 1U;
const uint16_t TX_BUFFER_LENGTH = 8U * MAX_QUEUED_FRAME;

CDPMRTX::CDPMRTX() :
m_buffer(TX_BUFFER_LENGTH),
m_poLen(0U),
m_delay(0U),
m_txDelay(240U)       // 200ms
{
}

void CDPMRTX::process()
{
  if (m_poLen == 0U && m_delay == 0U) {
    if (m_buffer.getData() == 0U)
      return;

    // The TX delay is sent as preamble, which may be any length (clause 6.1.6)
    if (!m_tx)
      m_delay = m_txDelay;
    else
      m_poLen = m_buffer.get();
  }

  uint16_t space = io.getSpace();

  while (space > 8U) {
    if (m_delay > 0U) {
      writeByte(DPMR_PREAMBLE_BYTE);
      m_delay--;
    } else if (m_poLen > 0U) {
      writeByte(m_buffer.get());
      m_poLen--;
    } else {
      return;
    }

    space -= 8U;
  }
}

// The host sends a flag byte and then the frame, sync included, as the
// receiver sends it. Each header is a message frame in its own right and
// goes out behind 72 bits of preamble (clause 4.2.2.1). One byte of
// preamble follows the end frame, so that the radio has sent all of it
// before the transmitter goes off.
uint8_t CDPMRTX::writeData(uint8_t type, const uint8_t* data, uint8_t length)
{
  uint8_t frame;
  uint8_t before = 0U;
  uint8_t after  = 0U;

  switch (type) {
    case DPMR_TYPE_HEADER:
      frame  = DPMR_HEADER_LENGTH_BYTES;
      before = DPMR_PREAMBLE_LENGTH_BYTES;
      break;
    case DPMR_TYPE_DATA:
      frame  = DPMR_DATA_LENGTH_BYTES;
      break;
    case DPMR_TYPE_EOT:
      frame  = DPMR_END_LENGTH_BYTES;
      after  = 1U;
      break;
    default:
      return 4U;
  }

  if (length != (frame + 1U))
    return 4U;

  uint8_t total = before + frame + after;
  if (m_buffer.getSpace() < (total + 1U))
    return 5U;

  m_buffer.put(total);

  for (uint8_t i = 0U; i < before; i++)
    m_buffer.put(DPMR_PREAMBLE_BYTE);

  for (uint8_t i = 0U; i < frame; i++)
    m_buffer.put(data[i + 1U]);

  for (uint8_t i = 0U; i < after; i++)
    m_buffer.put(DPMR_PREAMBLE_BYTE);

  return 0U;
}

void CDPMRTX::writeByte(uint8_t c)
{
  uint8_t bits[8U];

  for (uint8_t i = 0U; i < 8U; i++, c <<= 1)
    bits[i] = (c & 0x80U) == 0x80U ? 1U : 0U;

  io.write(bits, 8U);
}

void CDPMRTX::setTXDelay(uint8_t delay)
{
  m_txDelay = 300U + uint16_t(delay) * 6U;        // 500ms + tx delay
}

uint16_t CDPMRTX::getSpace() const
{
  return m_buffer.getSpace() / MAX_QUEUED_FRAME;
}
