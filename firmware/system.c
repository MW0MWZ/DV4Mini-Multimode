/*
 * DV4mini system layer. Register use follows the AT32UC3B datasheet
 * (doc32059L); the clock settings match the stock V01.77 firmware
 * (12 MHz crystal, PLL0 60 MHz main clock, PLL1 48 MHz USB clock).
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "uc3b.h"
#include "system.h"

/* ---------------------------------------------------------------- WDT */

/* TWDT = 2^(PSEL+1) / fRC, fRC about 115 kHz: PSEL 17 = about 2.3 s. */
#define WDT_PSEL_RUN    17u
/* The stock command 11 uses PSEL 14 (about 0.28 s) for its reset. */
#define WDT_PSEL_RESET  14u

static void wdt_write(uint32_t ctrl)
{
	WDT_CTRL = WDT_KEY1 | ctrl;
	WDT_CTRL = WDT_KEY2 | ctrl;
}

void wdt_start(void)
{
	wdt_write(WDT_PSEL(WDT_PSEL_RUN) | WDT_CTRL_EN);
	WDT_CLR = 0;
}

void wdt_kick(void)
{
	WDT_CLR = 0;
}

/* ------------------------------------------------------------- clocks */

#define OSCCTRL0_CRYSTAL_G3   0x00000307u /* MODE 7 (>8 MHz), STARTUP 3 */
#define PLL0_60MHZ            0x3F09010Du /* 12 MHz x10 /1 = 120 MHz VCO, /2 */
#define PLL1_48MHZ            0x3F07010Du /* 12 MHz x8  /1 =  96 MHz VCO, /2 */
#define GCCTRL_PLL1_ON        0x00000007u /* OSCSEL 1, PLLSEL 1, CEN */
#define POSCSR_CKRDY          (1u << 5)

static void wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t want)
{
	/* Bounded: the watchdog is running if anything never settles. */
	uint32_t n = 2000000u;
	while (((*reg & mask) != want) && --n)
		;
}

void clocks_init(void)
{
	/* The bootloader may have left PLL0 selected with its own settings:
	 * run from the RC oscillator while everything is set up again. */
	PM_MCCTRL &= ~PM_MCCTRL_MCSEL_MASK;
	if (PM_CKSEL != 0) {
		PM_CKSEL = 0;               /* no bus dividers */
		wait_bits(&PM_POSCSR, POSCSR_CKRDY, POSCSR_CKRDY);
	}

	if (!(PM_POSCSR & PM_POSCSR_OSC0RDY)) {
		PM_OSCCTRL0 = OSCCTRL0_CRYSTAL_G3;
		PM_MCCTRL |= PM_MCCTRL_OSC0EN;
		wait_bits(&PM_POSCSR, PM_POSCSR_OSC0RDY, PM_POSCSR_OSC0RDY);
	}

	PM_PLL0 = 0;                        /* off, so LOCK0 is fresh */
	wait_bits(&PM_POSCSR, PM_POSCSR_LOCK0, 0);
	PM_PLL0 = PLL0_60MHZ;
	wait_bits(&PM_POSCSR, PM_POSCSR_LOCK0, PM_POSCSR_LOCK0);

	FLASHC_FCR |= FLASHC_FCR_FWS;       /* 1 wait state above 30 MHz */
	PM_MCCTRL = (PM_MCCTRL & ~PM_MCCTRL_MCSEL_MASK) | PM_MCCTRL_MCSEL_PLL0;

	PM_GCCTRL(PM_GCLK_USBB) = 0;        /* USB clock off while PLL1 changes */
	PM_PLL1 = 0;
	wait_bits(&PM_POSCSR, PM_POSCSR_LOCK1, 0);
	PM_PLL1 = PLL1_48MHZ;
	wait_bits(&PM_POSCSR, PM_POSCSR_LOCK1, PM_POSCSR_LOCK1);
	PM_GCCTRL(PM_GCLK_USBB) = GCCTRL_PLL1_ON;
}

/* -------------------------------------------------------------- timing */

static uint32_t ms_count;
static uint32_t ms_last;

uint32_t millis(void)
{
	uint32_t now = cpu_count();
	uint32_t elapsed = now - ms_last;
	if (elapsed >= CYCLES_PER_MS) {
		uint32_t n = elapsed / CYCLES_PER_MS;
		ms_count += n;
		ms_last += n * CYCLES_PER_MS;
	}
	return ms_count;
}

void delay_ms(uint32_t ms)
{
	uint32_t start = millis();
	while (millis() - start < ms)
		wdt_kick();
}

/* --------------------------------------------------------------- faults */

struct fault_record g_fault __attribute__((section(".noinit")));

void fault_handler(uint32_t offset, uint32_t sr, uint32_t pc)
	__attribute__((noreturn));

void fault_handler(uint32_t offset, uint32_t sr, uint32_t pc)
{
	cpu_irq_disable();
	g_fault.magic  = FAULT_MAGIC;
	g_fault.offset = offset;
	g_fault.sr     = sr;
	g_fault.pc     = pc;
	g_fault.ecr    = __builtin_mfsr(SYSREG_ECR);
	wdt_write(WDT_PSEL(WDT_PSEL_RESET) | WDT_CTRL_EN);
	for (;;)
		;
}

/* An interrupt group that is never enabled cannot fire; these keep the
 * stubs in crt0.S linkable until the real handlers exist. */
void spi0_isr(void) __attribute__((weak));
void spi0_isr(void)
{
}

/* ------------------------------------------------------------ fail-safe */

/* PM GPLP0 keeps its value across watchdog and other resets (not across
 * power-on). Upper half: magic, lower half: failed start count. */
#define BOOTCOUNT_MAGIC   0xD4B00000u
#define BOOTCOUNT_MAX     3u
/* No host contact within this time after start: ask for the bootloader.
 * Development safety net; generous so a slowly booting Pi is not caught. */
#define HOST_WAIT_MS      120000u

static uint8_t host_ok;

void failsafe_boot(void)
{
	uint32_t v = PM_GPLP0;
	uint32_t n = ((v & 0xFFFF0000u) == BOOTCOUNT_MAGIC) ? (v & 0xFFFFu) + 1u
							    : 1u;
	PM_GPLP0 = BOOTCOUNT_MAGIC | n;
	if (n > BOOTCOUNT_MAX) {
		PM_GPLP0 = 0;
		bootloader_request();
	}
}

void failsafe_ok(void)
{
	if (!host_ok) {
		host_ok = 1;
		PM_GPLP0 = 0;
	}
}

void failsafe_poll(void)
{
	if (!host_ok && millis() > HOST_WAIT_MS) {
		PM_GPLP0 = 0;
		bootloader_request();
	}
}

/* ---------------------------------------------------- bootloader request */

#define BOOTREQ_ADDR   0x8000FFFCu
#define BOOTREQ_VALUE  0x55555555u
#define BOOTREQ_PAGE   ((BOOTREQ_ADDR - FLASH_BASE) / FLASH_PAGE_BYTES) /* 127 */

static void flashc_wait(void)
{
	while (!(FLASHC_FSR & FLASHC_FSR_FRDY))
		;
}

void bootloader_request(void)
{
	volatile uint32_t *page = (volatile uint32_t *)
		(FLASH_BASE + BOOTREQ_PAGE * FLASH_PAGE_BYTES);
	uint32_t i;

	cpu_irq_disable();
	WDT_CLR = 0;

	/* As the stock firmware (ASF flashc_memcpy with erase): clear the
	 * page buffer, load it with the page as it is plus the request word,
	 * erase the page, write it. Writes to flash addresses go to the page
	 * buffer (datasheet 14.4.6). */
	flashc_wait();
	FLASHC_FCMD = FLASHC_KEY | FLASHC_CMD_CPB;
	flashc_wait();
	for (i = 0; i < FLASH_PAGE_BYTES / 4u; i++) {
		uint32_t a = (uint32_t)&page[i];
		page[i] = (a == BOOTREQ_ADDR) ? BOOTREQ_VALUE : page[i];
	}
	FLASHC_FCMD = FLASHC_KEY | FLASHC_PAGEN(BOOTREQ_PAGE) | FLASHC_CMD_EP;
	flashc_wait();
	FLASHC_FCMD = FLASHC_KEY | FLASHC_PAGEN(BOOTREQ_PAGE) | FLASHC_CMD_WP;
	flashc_wait();

	/* Reset through the watchdog, as stock (0x55000E01 / 0xAA000E01). */
	wdt_write(WDT_PSEL(WDT_PSEL_RESET) | WDT_CTRL_EN);
	for (;;)
		;
}
