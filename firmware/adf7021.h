/*
 * ADF7021 control bus (3-wire write, SREAD readback, CE), bit-banged on
 * the pins the stock firmware uses: SCLK PA20, SDATA PA22, SLE PA23,
 * SREAD PA21, CE PA07. Timing per ADF7021 datasheet Rev. D, Table 6 and
 * Figures 2/3.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef ADF7021_H
#define ADF7021_H

#include <stdint.h>

/* R7 readback selections (datasheet Register 7, Figure 57). */
#define ADF_RB_AFC        0x107u    /* AFC word, valid while receiving FSK */
#define ADF_RB_RSSI       0x147u    /* ADC mode 00: RSSI */
#define ADF_RB_FILTER_CAL 0x187u    /* IF filter calibration result */
#define ADF_RB_SILICON    0x1C7u    /* silicon revision, valid after power-up */

void     adf_pins_init(void);       /* all outputs low, CE low (chip off) */
void     adf_ce(int on);            /* CE low erases every register */
void     adf_write(uint32_t word);  /* 32 bits MSB first, latch on SLE */
void     adf_shift(uint32_t word);  /* the 32 bits only, SLE stays low */
void     adf_latch(void);           /* SLE pulse: latch what was shifted */
uint16_t adf_readback(uint32_t r7); /* write R7, then 18 clocks on SREAD */

#endif
