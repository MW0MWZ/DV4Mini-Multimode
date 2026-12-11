/*
 * Compact adaptation of the MMDVM_HS POCSAG transmitter.
 *
 *   Copyright (C) 2015,2016,2017,2018 by Jonathan Naylor G4KLX
 *   Copyright (C) 2018,2019 by Andy Uribe CA6JAU
 *   Copyright (C) 2019 by Florian Wolters DF2ET
 *   Copyright (C) 2026 by Mike WG5EEK (DVMEGA-Multimode)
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
#include "Globals.h"
#include "SerialRB.h"

// TX only, mode 6. Lives in the shared TX storage like the voice encoders and
// uses the same shared SerialRB, so only one encoder owns it at a time.
class CPOCSAGTX {
public:
  static constexpr uint8_t BATCH_BYTES = 68U; // sync + 16 codewords
  CPOCSAGTX() : m_buffer(), m_remaining(0U), m_preamble(0U), m_delay(72U) {}
  void setTXDelay(uint8_t delay) {
    const uint16_t n = 72U + (uint16_t(delay) * 3U) / 2U;
    m_delay = n > 150U ? 150U : uint8_t(n);
  }
  bool pending() const { return m_remaining || m_preamble || m_buffer.getData(); }
  uint8_t getSpace() const { return m_buffer.getSpace() / BATCH_BYTES; }
  uint8_t writeData(const uint8_t* data, uint8_t length) {
    if (length != BATCH_BYTES) return 4U;
    if (!getSpace()) return 5U;
    for (uint8_t i = 0; i < BATCH_BYTES; ++i) m_buffer.put(data[i]);
    return 0U;
  }
  void process() {
    uint16_t space = io.getSpace();
    while (space >= 8U) {
      if (!m_remaining) {
        if (m_buffer.getData() < BATCH_BYTES) return;
        m_remaining = BATCH_BYTES;
        if (!m_tx) m_preamble = m_delay;
      }
      uint8_t byte;
      if (m_preamble) { byte = 0xAAU; --m_preamble; }
      else { byte = m_buffer.get(); --m_remaining; }
      for (uint8_t mask = 0x80U; mask; mask >>= 1) {
        uint8_t bit = (byte & mask) != 0U;
        io.write(&bit, 1U);
      }
      space -= 8U;
    }
  }
private:
  CSerialRB m_buffer;
  uint8_t m_remaining, m_preamble, m_delay;
};
