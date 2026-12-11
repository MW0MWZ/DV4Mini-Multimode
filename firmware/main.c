/*
 * DV4Mini-Multimode: MMDVM_HS-protocol firmware for the DV4mini stick
 * (AT32UC3B064 + ADF7021), built on the DVMEGA-Multimode modem.
 *
 * LED: one RGB LED, active low: PA15 red, PA14 green, PA13 blue. Each mode
 * has its own colour (mode_rgb); patterns:
 *   standby:            red, flashing 3 times a second
 *   listening in mode:  mode colour, flashing 3 times a second
 *   receiving:          mode colour, flashing 10 times a second
 *   transmitting:       mode colour, solid
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "uc3b.h"
#include "system.h"
#include "usb_cdc.h"
#include "board.h"

#define LED_BLUE  13    /* stock idle colour, assumed blue (RGB LED) */
#define LED_GREEN 14
#define LED_RED   15
#define LED_MASK ((1u << LED_BLUE) | (1u << LED_GREEN) | (1u << LED_RED))
#define FAST_PERIOD_MS 333u  /* standby and listening: 3 flashes a second */
#define RX_PERIOD_MS 100u    /* receiving: 10 flashes a second */

/* Colour per mode (MMDVM mode number), red/green/blue brightness 0-15.
 * Red alone is standby. */
static const uint8_t mode_rgb[9][3] = {
	{ 15,  0,  0 },     /* 0 standby: red */
	{  0, 15, 15 },     /* 1 D-Star: light blue / cyan */
	{  3, 15,  3 },     /* 2 DMR: light green */
	{ 15, 15,  0 },     /* 3 YSF (wide and narrow): yellow */
	{  8,  0, 15 },     /* 4 P25: purple */
	{  0,  0, 15 },     /* 5 NXDN: blue */
	{ 15,  0,  8 },     /* 6 POCSAG: pink / magenta */
	{ 15, 15, 15 },     /* 7 M17: white */
	{ 15,  6,  0 },     /* 8 dPMR: orange */
};

static void led_init(void)
{
	GPIO_OVRS(0) = LED_MASK;            /* off (active low) */
	GPIO_ODERS(0) = LED_MASK;
	GPIO_GPERS(0) = LED_MASK;
}

static void led(uint8_t pin, int on)
{
	if (on)
		GPIO_OVRC(0) = 1u << pin;
	else
		GPIO_OVRS(0) = 1u << pin;
}

/* MMDVM_SET_LIGHTS (WPSD MMDVM_HS CIO::setLights, MMDVM-Host [Modem]
 * LightsOff, ServiceLight, IdleLights, CallLights, RXTXLights), on this
 * stick's one colour LED:
 *   0  1: dark, whatever the rest says
 *   1  standby (no mode): 0 blink (red, 3 a second), 1 brief (a short red
 *      blink every 20 s), 2 steady red, 3 dark
 *   2  while the scan listens: 0 cycle (the scanned mode's colour), 1 quiet
 *      (standby)
 *   3  the mode colour during a call and while the host holds a mode
 *   4  the RX and TX patterns (receive flash, transmit solid)
 *   5-7 which lights show NXDN, M17, POCSAG: checked, unused (every mode
 *      has its own colour); 8 service light inverted: checked, unused.
 * 0xFF (LIGHTS_BUILT) in 1, 2, 5-7: this build's choice. */
#define SRV_BLINK   0u
#define SRV_BRIEF   1u
#define SRV_STEADY  2u
#define SRV_OFF     3u
#define LIGHTS_BUILT 0xFFu
static uint8_t lights_off, srv_style = SRV_BLINK, quiet_scan = 1u;
static uint8_t call_lights = 1u, rxtx_lights = 1u;

uint8_t lights_set(const uint8_t *p, uint8_t n)
{
	uint8_t i;

	if (n < 8u)
		return 4u;
	if (p[0] > 1u || p[3] > 1u || p[4] > 1u)
		return 4u;
	if (p[1] > SRV_OFF && p[1] != LIGHTS_BUILT)
		return 4u;
	if (p[2] > 1u && p[2] != LIGHTS_BUILT)
		return 4u;
	for (i = 5u; i < 8u; i++)
		if (p[i] > 3u && p[i] != LIGHTS_BUILT)
			return 4u;
	if (n > 8u && p[8] > 1u)
		return 4u;
	lights_off = p[0];
	srv_style = p[1] == LIGHTS_BUILT ? SRV_BLINK : p[1];
	quiet_scan = p[2] == LIGHTS_BUILT ? 1u : p[2];
	call_lights = p[3];
	rxtx_lights = p[4];
	return 0u;
}

/* Colour mixing: each pass adds the channel's brightness to its total
 * and lights the LED when the total passes 16, so the average duty is
 * brightness/16 whatever the main loop's rate. */
static void led_rgb(const uint8_t *rgb, int on)
{
	static const uint8_t pin[3] = { LED_RED, LED_GREEN, LED_BLUE };
	static uint8_t acc[3];
	uint8_t i;

	for (i = 0; i < 3; i++) {
		acc[i] = (uint8_t)(acc[i] + (on ? rgb[i] : 0u));
		led(pin[i], acc[i] >= 16u);
		acc[i] &= 15u;
	}
}

int main(void)
{
	uint32_t rcause = PM_RCAUSE;
	int tx, rx, m, on, scan;
	uint32_t t;

	wdt_start();
	failsafe_boot();
	clocks_init();
	led_init();
	board_init(rcause);
	usb_init();
	__builtin_csrf(17);                 /* I0M: USB at level 0 */
	__builtin_csrf(18);                 /* I1M: SPI0 at level 1 (timed R0) */
	cpu_irq_enable();

	for (;;) {
		wdt_kick();
		usb_poll();
		failsafe_poll();
		board_poll();

		/* Transmit: solid. Receiving: really fast flash. Listening in a mode,
		 * or standby (red): fast flash. All 50% duty. */
		tx = board_tx_active();
		rx = !tx && board_decoding();
		m = board_led_mode();
		if (m < 0 || m > 8)
			m = 0;
		scan = 0;
		if (m == 0 && !quiet_scan) {
			m = board_led_scan();       /* the mode the scan listens for */
			scan = m != 0;
		}
		if (m < 0 || m > 8)
			m = 0;
		t = millis();
		if (lights_off)
			on = 0;
		else if (tx || rx)
			on = !rxtx_lights ? 0 : tx ? 1 :
			     t % RX_PERIOD_MS < RX_PERIOD_MS / 2u;
		else if (m != 0)
			on = (scan || call_lights) &&
			     t % FAST_PERIOD_MS < FAST_PERIOD_MS / 2u;
		else if (srv_style == SRV_OFF)
			on = 0;
		else if (srv_style == SRV_STEADY)
			on = 1;
		else if (srv_style == SRV_BRIEF)
			on = t % 20000u < 100u;
		else
			on = t % FAST_PERIOD_MS < FAST_PERIOD_MS / 2u;
		led_rgb(mode_rgb[m], on);
	}
}
