/*
 * DV4mini radio: ADF7021 set-up per mode and the SPI0 slave data path.
 * The ADF7021 runs in SPI mode (R0 DB28 + R15 DB19:17 = 7): receive bits
 * on TxRxDATA, transmit bits into TxRxCLK, bit clock on CLKOUT, all wired
 * to SPI0 (slave). Bits travel MSB first in each byte, in air order.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef RADIO_H
#define RADIO_H

#include <stdint.h>
#include "rf_plan.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Which variant this stick is: 1 for a 2 m board, 0 for a 70 cm one, from
 * the factory byte the vendor bootloader holds at 0x800007F0 (bit 7 set =
 * 2 m). Cheap enough to call anywhere: one flash read. */
int      radio_band_vhf(void);

/* Frequency check and R0 word. Both the RF and the receive LO
 * (RF - 100 kHz) must sit inside the board's VCO range, and the channel
 * inside the amateur allocation and outside the satellite sub-band:
 *   70 cm  receive 431.200-450.000 MHz, transmit 431.100-450.000 MHz
 *          (internal-inductor VCO with divide-by-2, datasheet Table 1),
 *          435-438 MHz refused; JAPAN=1 stops at 440 MHz.
 *   2 m    receive and transmit 144.000-148.000 MHz (external-inductor
 *          VCO), 145.800-146.000 MHz refused; JAPAN=1 stops at 146 MHz.
 * Returns 0 if refused. */
int      radio_r0(uint32_t hz, int rx, uint32_t *word);

void     radio_init(void);                 /* pins, chip off */
void     radio_off(void);                  /* CE low, data path stopped */
/* Power up and receive with plan p on rx_hz (datasheet Figure 55). */
int      radio_rx(const struct rf_plan *p, uint32_t rx_hz);
/* Switch to transmit on tx_hz: dev_hz scaled by level/128, PA level 0-63. */
int      radio_tx_start(uint32_t tx_hz, uint16_t dev_hz, uint8_t mod,
			uint8_t level, uint8_t pa);
/* True once every queued byte has gone out (plus the pipeline). */
int      radio_tx_drained(void);
/* PA ramp down, back to receive on the frequency of the last radio_rx. */
void     radio_tx_stop(void);
int      radio_transmitting(void);

uint32_t radio_rx_count(void);             /* bytes waiting */
int      radio_rx_get(void);               /* -1 if none */
uint32_t radio_tx_space(void);             /* bytes free */
uint32_t radio_tx_count(void);             /* bytes queued */
void     radio_tx_put(uint8_t b);
void     radio_tx_flush(void);             /* drop what is queued */

/* Received bytes and SPI overruns so far (MMDVMCal interrupt counter). */
void     radio_counts(uint32_t *rx_bytes, uint32_t *overruns);

#ifdef DV4MINI_DEBUG
struct radio_diag {
	uint32_t rx_bytes, rx_drops, tx_bytes, tx_underruns, overruns, late;
	uint32_t shift_cyc, bit_cyc;               /* last timed R0 switch */
	uint32_t entry[2], wait[2], edge[2][6];    /* [0] Tx->Rx, [1] Rx->Tx */
	uint32_t clk[12];                          /* CLKOUT edges now */
	uint16_t rssi_raw;
	uint8_t  lock, state;
};
/* Debug build: full snapshot. Busy-waits to sample CLKOUT and reads RSSI
 * back from the chip, so only for the diagnostic commands. */
void     radio_diag(struct radio_diag *d);
#endif
int      radio_readbacks(uint16_t *afc, uint16_t *rssi);
int      radio_rssi(uint16_t *rssi);
uint32_t radio_demod_hz(void);

#ifdef __cplusplus
}
#endif

#endif
