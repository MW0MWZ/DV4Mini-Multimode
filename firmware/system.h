/*
 * DV4mini system layer: clocks, watchdog, timing, fault record,
 * boot fail-safe and the bootloader request.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdint.h>

#define CPU_HZ          60000000u
#define CYCLES_PER_MS   (CPU_HZ / 1000u)

void     wdt_start(void);
void     wdt_kick(void);
void     clocks_init(void);

uint32_t millis(void);          /* call at least every 71 s (COUNT wraps) */
void     delay_ms(uint32_t ms); /* keeps the watchdog fed */

/* Boot fail-safe: count starts that did not reach a working host link.
 * After too many, or if no host speaks to us in time, the stick asks the
 * vendor bootloader to wait for a new image. */
void     failsafe_boot(void);   /* first thing after the watchdog starts */
void     failsafe_ok(void);     /* host link proven: clear the count */
void     failsafe_poll(void);   /* main loop: enforce the time limit */

/* Exactly what the stock firmware's command 11 does: set the bootloader
 * request word at 0x8000FFFC (keeping the rest of the page, which holds
 * the unit ID), then let the watchdog reset the chip. Never returns. */
void     bootloader_request(void) __attribute__((noreturn));

/* Last fault, kept in .noinit RAM across the watchdog reset. */
struct fault_record {
	uint32_t magic;
	uint32_t offset;   /* EVBA offset of the exception, -1 = scall */
	uint32_t sr;
	uint32_t pc;
	uint32_t ecr;
};
extern struct fault_record g_fault;
#define FAULT_MAGIC 0xFA17C0DEu

#endif
