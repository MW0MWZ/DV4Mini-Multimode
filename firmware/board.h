/*
 * DV4mini board glue (board.cpp), C interface for main.c.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>

void board_init(uint32_t reset_cause);
void board_poll(void);
int  board_tx_active(void);
int  board_decoding(void);
int  board_led_mode(void);
int  board_led_scan(void);
/* MMDVM_SET_LIGHTS (WPSD MMDVM_HS, 0x0F): main.c. 0 or a NAK code. */
uint8_t lights_set(const uint8_t *p, uint8_t n);
int  board_host_live(void);

#endif
