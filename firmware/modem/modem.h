/*
 * Modem layer interface.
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
// Protocol integration test only: no GPIO, no ADF7021 register writes, no RF.
void modemFeed(uint8_t byte);
void modemTick();
void modemResetParser();
void modemRxBit(bool bit);
void modemOutput(uint8_t byte);
uint32_t modemBits();
uint32_t modemRxHz();
uint32_t modemTxHz();
uint32_t modemRxReg();
uint32_t modemTxReg();
// Shared decoder/scan control; only foreground may change active mode.
uint8_t modemActiveMode();
uint8_t modemHostMode();
bool modemDecoded();
bool modemCanScan();
uint8_t modemEnabled();
bool modemLowYSF();
bool modemScanSelect(uint8_t mode);
void modemRxReset();

uint16_t modemRFGeneration();
bool modemRxReady();

bool modemTxPending();
void modemTxAbort();

uint8_t modemTxLevel();
uint8_t modemRFPower();

// Valid status poll event and fail-closed reset to idle on host loss.
void modemHostLost();

// Host protocol latched by the first valid frame: 0 none yet, 1 MMDVM, 2 DV-RPTR.
uint8_t modemProtocol();

// MMDVMCal state from SET_CONFIG (92, 96, 98, 99, 100), 0 when not calibrating.
uint8_t modemCalState();

