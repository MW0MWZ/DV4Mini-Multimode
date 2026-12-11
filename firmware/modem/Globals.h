/*
 * Globals shared by the protocol classes; after MMDVM_HS Globals.h.
 *
 *   Copyright (C) 2015,2016,2020 by Jonathan Naylor G4KLX
 *   Copyright (C) 2016,2017,2018,2019 by Andy Uribe CA6JAU
 *   Copyright (C) 2019 by Florian Wolters DF2ET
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
#include "Arduino.h"
#include "Config.h"
#include "Debug.h"
extern bool m_tx;
class TestIO { public: void setDecode(bool); uint16_t getSpace() const; void write(uint8_t*,uint16_t); };
extern TestIO io;
class TestSerial { public:
void writeDStarHeader(const uint8_t*,uint8_t);
void writeDStarData(const uint8_t*,uint8_t);
void writeYSFData(const uint8_t*,uint8_t);
void writeP25Hdr(const uint8_t*,uint8_t);
void writeP25Ldu(const uint8_t*,uint8_t);
void writeNXDNData(const uint8_t*,uint8_t);
void writeM17LinkSetup(const uint8_t*,uint8_t);
void writeM17Stream(const uint8_t*,uint8_t);
void writeM17Packet(const uint8_t*,uint8_t);
void writeDStarLost();
void writeDStarEOT();
void writeYSFLost();
void writeP25Lost();
void writeNXDNLost();
void writeM17EOT();
void writeM17Lost();
void writeDMRData(bool,const uint8_t*,uint8_t); void writeDMRLost(bool);
void writeDPMR(uint8_t,const uint8_t*,uint8_t);
}; extern TestSerial serial;
// MMDVMCal calibration states (MMDVM_HS numbering), set by SET_CONFIG.
constexpr uint8_t STATE_DMRDMO1K=92; constexpr uint8_t STATE_RSSICAL=96;
constexpr uint8_t STATE_DMRCAL=98; constexpr uint8_t STATE_DSTARCAL=99;
constexpr uint8_t STATE_INTCAL=100;
extern uint8_t m_calState;
extern uint32_t m_modeTimerCnt;
