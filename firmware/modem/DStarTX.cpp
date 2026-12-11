#include "Arduino.h"
/*
 *   Copyright (C) 2009-2016 by Jonathan Naylor G4KLX
 *   Copyright (C) 2016,2017 by Andy Uribe CA6JAU
 *   Copyright (C) 2026 by Mike WG5EEK (changes for DVMEGA-Multimode)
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
#include "DStarTX.h"

#include "DStarDefines.h"

const uint8_t BIT_SYNC = 0xAAU;

const uint8_t FRAME_SYNC[] = {0xEAU, 0xA6U, 0x00U};

const uint8_t BIT_MASK_TABLE[] = {0x80U, 0x40U, 0x20U, 0x10U, 0x08U, 0x04U, 0x02U, 0x01U};


const uint8_t SCRAMBLE_TABLE_TX[] PROGMEM = {
  0x00U, 0xF7U, 0x34U, 0x09U, 0x44U, 0x46U, 0xD7U, 0x06U, 0xB3U, 0x72U,
  0xDEU, 0x42U, 0xF5U, 0xA5U, 0xD8U, 0xF1U, 0x87U, 0x7BU, 0x9AU, 0x04U,
  0x22U, 0xA3U, 0x6BU, 0x83U, 0x59U, 0x39U, 0x6FU, 0xA1U, 0xFAU, 0x52U,
  0xECU, 0xF8U, 0xC3U, 0x3DU, 0x4DU, 0x02U, 0x91U, 0xD1U, 0xB5U, 0xC1U,
  0xACU, 0x9CU, 0xB7U, 0x50U, 0x7DU, 0x29U, 0x76U, 0xFCU, 0xE1U, 0x9EU,
  0x26U, 0x81U, 0xC8U, 0xE8U, 0xDAU, 0x60U, 0x56U, 0xCEU, 0x5BU, 0xA8U,
  0xBEU, 0x14U, 0x3BU, 0xFEU, 0x70U, 0x4FU, 0x93U, 0x40U, 0x64U, 0x74U,
  0x6DU, 0x30U, 0x2BU, 0xE7U, 0x2DU, 0x54U, 0x5FU, 0x8AU, 0x1DU, 0x7FU,
  0xB8U, 0xA7U, 0x49U, 0x20U, 0x32U, 0xBAU, 0x36U, 0x98U, 0x95U, 0xF3U,
  0x06U};

const uint8_t DSTAR_HEADER = 0x00U;
const uint8_t DSTAR_DATA   = 0x01U;
const uint8_t DSTAR_EOT    = 0x02U;

CDStarTX::CDStarTX() :
m_buffer(),
m_poBuffer(),
m_poLen(0U),
m_poPtr(0U),
m_txDelay(60U),      // 100ms
m_delay(false)
{
}

void CDStarTX::process()
{
  if (m_buffer.getData() == 0U && m_poLen == 0U)
    return;

  uint8_t type = m_buffer.peek();

  if (type == DSTAR_HEADER && m_poLen == 0U) {
    if (!m_tx) {
      m_delay = true;
      m_poLen = m_txDelay;
    } else {
      m_delay = false;
      // Pop the type byte off
      m_buffer.get();

      uint8_t header[DSTAR_HEADER_LENGTH_BYTES];
      for (uint8_t i = 0U; i < DSTAR_HEADER_LENGTH_BYTES; i++)
        header[i] = m_buffer.get();

      txHeader(header, m_poBuffer + 2U);
      m_poBuffer[0U] = FRAME_SYNC[0U];
      m_poBuffer[1U] = FRAME_SYNC[1U];
      m_poBuffer[2U] |= FRAME_SYNC[2U];
      m_poLen = 85U;
    }

    m_poPtr = 0U;
  }
 
  if (type == DSTAR_DATA && m_poLen == 0U) {
    m_delay = false;

    // Pop the type byte off
    m_buffer.get();

    for (uint8_t i = 0U; i < DSTAR_DATA_LENGTH_BYTES; i++)
      m_poBuffer[m_poLen++] = m_buffer.get();

    m_poPtr = 0U;
  }

  if (type == DSTAR_EOT && m_poLen == 0U) {
    m_delay = false;
    // Pop the type byte off
    m_buffer.get();

    for (uint8_t j = 0U; j < 3U; j++) {
      for (uint8_t i = 0U; i < DSTAR_EOT_LENGTH_BYTES; i++)
        m_poBuffer[m_poLen++] = DSTAR_EOT_BYTES[i];
    }
     
    m_poPtr = 0U;
  }

  if (m_poLen > 0U) {
    uint16_t space = io.getSpace();
    
    while (space > 8U) {
      if (m_delay) {
        m_poPtr++;
        writeByte(BIT_SYNC);
      }
      else
        writeByte(m_poBuffer[m_poPtr++]);    

      space -= 8U;
      
      if (m_poPtr >= m_poLen) {
        m_poPtr = 0U;
        m_poLen = 0U;
        m_delay = false;
        return;
      }
    }
  }
}

uint8_t CDStarTX::writeHeader(const uint8_t* header, uint8_t length)
{
  if (length != DSTAR_HEADER_LENGTH_BYTES)
    return 4U;

  uint16_t space = m_buffer.getSpace();
  if (space < (DSTAR_HEADER_LENGTH_BYTES + 1U)) {
    DEBUG2("DStarTX: header space available", space);
    return 5U;
  }

  m_buffer.put(DSTAR_HEADER);

  for (uint8_t i = 0U; i < DSTAR_HEADER_LENGTH_BYTES; i++)
    m_buffer.put(header[i]);
    
  return 0U;
}

uint8_t CDStarTX::writeData(const uint8_t* data, uint8_t length)
{
  if (length != DSTAR_DATA_LENGTH_BYTES)
    return 4U;

  uint16_t space = m_buffer.getSpace();
  if (space < (DSTAR_DATA_LENGTH_BYTES + 1U)) {
    DEBUG2("DStarTX: data space available", space);
    return 5U;
  }

  m_buffer.put(DSTAR_DATA);

  for (uint8_t i = 0U; i < DSTAR_DATA_LENGTH_BYTES; i++)
    m_buffer.put(data[i]);
    
  return 0U;
}

uint8_t CDStarTX::writeEOT()
{
  uint16_t space = m_buffer.getSpace();
  if (space < 1U) {
    DEBUG2("DStarTX: EOT space available", space);
    return 5U;
  }

  m_buffer.put(DSTAR_EOT);

  return 0U;
}

void CDStarTX::txHeader(const uint8_t* in, uint8_t* out) const
{
  ::memset(out, 0, 83U);
  uint8_t d1=0U,d2=0U;
  // The first four bits of out are reserved for the frame sync.
  DStarHeaderInterleaver interleaver;
  for(uint16_t i=0;i<DSTAR_FEC_SECTION_LENGTH_BITS/2;i++){
    uint8_t d=(i<328U && (in[i>>3] & (1U<<(i&7))))?1U:0U;
    uint8_t g0=(d+d2)&1U,g1=(d+d1+d2)&1U;d2=d1;d1=d;
    const uint16_t pos1=interleaver.next()+4U;
    const uint16_t pos0=interleaver.next()+4U;
    if(g1)out[pos1>>3]|=uint8_t(1U<<(pos1&7));
    if(g0)out[pos0>>3]|=uint8_t(1U<<(pos0&7));
  }
  uint8_t i;
  // Scramble the header
  for (i = 0U; i < 83U; i++)
    out[i] ^= pgm_read_byte(&SCRAMBLE_TABLE_TX[i]);
}

void CDStarTX::writeByte(uint8_t c)
{
  uint8_t bit;
  uint8_t mask = 0x01U;
  
  for (uint8_t i = 0U; i < 8U; i++) {
    if ((c & mask) == mask)
      bit = 1U;
    else
      bit = 0U;

    io.write(&bit, 1);
    mask <<= 1;
  }

}

void CDStarTX::setTXDelay(uint8_t delay)
{
  m_txDelay = 150U + uint16_t(delay) * 6U;        // 250ms + tx delay
}

uint16_t CDStarTX::getSpace() const
{
  return m_buffer.getSpace() / (DSTAR_DATA_LENGTH_BYTES + 1U);
}
