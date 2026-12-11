/*
 * ADF7021 control bus. Datasheet Rev. D: data is clocked in MSB first on
 * the rising edge of SCLK and latched into the register addressed by
 * DB3:0 on the rising edge of SLE. Readback (page 45): latch R7 with
 * READBACK set, keep SLE high, clock 18 times: the bit after the first
 * clock is ignored, the next 16 are RV16..RV1, the 18th returns SREAD to
 * tristate; then SLE goes low. All set-up/hold limits are tens of ns;
 * the half-period used here is about 0.5 us.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "uc3b.h"
#include "system.h"
#include "adf7021.h"

#define PIN_CE      7
#define PIN_SCLK    20
#define PIN_SREAD   21
#define PIN_SDATA   22
#define PIN_SLE     23
#define OUT_MASK    ((1u << PIN_CE) | (1u << PIN_SCLK) | \
		     (1u << PIN_SDATA) | (1u << PIN_SLE))

#define HI(p)   (GPIO_OVRS(0) = 1u << (p))
#define LO(p)   (GPIO_OVRC(0) = 1u << (p))

static void half_bit(void)
{
	/* ~30 cycles at 60 MHz plus the bus accesses: about 0.5 us. */
	volatile uint32_t n = 6;
	while (n--)
		;
}

void adf_pins_init(void)
{
	GPIO_OVRC(0) = OUT_MASK;              /* CE low: chip powered down */
	GPIO_ODERS(0) = OUT_MASK;
	GPIO_GPERS(0) = OUT_MASK;
	GPIO_ODERC(0) = 1u << PIN_SREAD;      /* input, pull-up as stock */
	GPIO_PUERS(0) = 1u << PIN_SREAD;
	GPIO_GPERS(0) = 1u << PIN_SREAD;
}

void adf_ce(int on)
{
	if (on) {
		HI(PIN_CE);
		/* Regulator ready: 10 us typ. (CREG 100 nF), 50 us typical
		 * power-up quoted in the text; allow 1 ms. */
		delay_ms(1);
	} else {
		LO(PIN_CE);
	}
}

void adf_shift(uint32_t word)
{
	int i;
	for (i = 31; i >= 0; i--) {
		if (word & (1u << i))
			HI(PIN_SDATA);
		else
			LO(PIN_SDATA);
		half_bit();                   /* t1 SDATA set-up */
		HI(PIN_SCLK);
		half_bit();                   /* t3 SCLK high */
		LO(PIN_SCLK);
	}
	LO(PIN_SDATA);
	half_bit();                           /* t5 SCLK to SLE */
}

void adf_latch(void)
{
	HI(PIN_SLE);
	half_bit();                           /* t6 SLE pulse width */
	LO(PIN_SLE);
	half_bit();
}

void adf_write(uint32_t word)
{
	adf_shift(word);
	adf_latch();
}

uint16_t adf_readback(uint32_t r7)
{
	uint16_t v = 0;
	int clk;

	adf_shift(r7);
	HI(PIN_SLE);                          /* latch, and stays high */
	half_bit();
	for (clk = 1; clk <= 18; clk++) {
		HI(PIN_SCLK);
		half_bit();                   /* t8: data valid < 25 ns */
		if (clk >= 2 && clk <= 17)
			v = (uint16_t)((v << 1) |
			    ((GPIO_PVR(0) >> PIN_SREAD) & 1u));
		LO(PIN_SCLK);
		half_bit();
	}
	LO(PIN_SLE);                          /* t10 after the last clock */
	half_bit();
	return v;
}
