/*
 * DV4mini board glue for the DVMEGA-Multimode modem (modem/): the
 * transport the protocol classes write to, the host lease, the idle-mode
 * scan, receive bit feed, transmit control and USB output.
 *
 * Copyright (C) 2026 MW0MWZ
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <stdint.h>
#include "modem/modem.h"
#include "modem/rf_profile.h"

extern "C" {
#include "uc3b.h"
#include "system.h"
#include "usb_cdc.h"
#include "radio.h"
#include "board.h"
}

/* ------------------------------------------------------------- output */

static uint8_t out_buf[512];
static uint16_t out_len;
#ifdef DV4MINI_DEBUG
static uint32_t out_drops;     /* dropped host bytes, for DIAG */
#endif

void modemOutput(uint8_t b)
{
	if (out_len < sizeof(out_buf))
		out_buf[out_len++] = b;
#ifdef DV4MINI_DEBUG
	else
		out_drops++;
#endif
}

/* Frames are only ever complete here: everything one call produced. */
static void out_flush(void)
{
	if (!out_len)
		return;
	if (usb_tx_space() >= out_len)
		usb_write(out_buf, out_len);
#ifdef DV4MINI_DEBUG
	else
		out_drops += out_len;
#endif
	out_len = 0;
}

/* ------------------------------------------------------- host lease */

/* Only a complete GET_STATUS renews it (modem.cpp); 2 s as MMDVM_HS. */
#define HOST_TIMEOUT_MS 2000u
static uint32_t host_since;
static bool host_live;
#ifdef DV4MINI_DEBUG
static uint16_t host_losses;   /* leases that ran out, for DIAG */
#endif

void transportStatusPoll()
{
	host_since = millis();
	host_live = true;
	failsafe_ok();
}

/* ------------------------------------------------------------- transmit */

/* Longest single transmission before the stick gives up on its own.
 * A POCSAG batch or a long DMR/YSF over is well under this. */
#define TX_LIMIT_MS 300000u

enum { TXS_IDLE, TXS_ON, TXS_DRAIN };
static uint8_t txs;
static uint32_t tx_started;
static uint8_t tx_acc, tx_nbits;
static bool tx_four;        /* plan's Gray-map inversion for this mode */

static bool fault;

uint16_t transportSpace()
{
	uint32_t s = radio_tx_space();
	if (s > 1000u)
		s = 1000u;
	return (uint16_t)(s * 8u - tx_nbits);
}

void transportWrite(bool b)
{
	/* Fixed polarity per mode, as MMDVM_HS (R2 DB28-29), which ignores
	 * the host's TXInvert: 4FSK uses the receive transform (one Gray
	 * mapping for TX and RX, datasheet Figure 43); D-Star is sent as is
	 * (MMDVM_HS 0b00); POCSAG inverted (MMDVM_HS 0b10). */
	uint8_t bit = (uint8_t)((b ? 1u : 0u) ^ (tx_four ? 1u :
				(modemActiveMode() == 6 ? 1u : 0u)));
	tx_acc = (uint8_t)((tx_acc << 1) | bit);
	if (++tx_nbits == 8u) {
		radio_tx_put(tx_acc);
		tx_nbits = 0;
		tx_acc = 0;
	}
}

bool transportBusy()
{
	return txs != TXS_IDLE || tx_nbits != 0 || radio_tx_count() != 0u;
}

bool transportAccepting()
{
	return host_live && !fault;
}

bool transportClaimData() { return true; }
bool transportReleaseData() { return true; }

/* ------------------------------------------------------------ frequency */

bool uhfReg0(uint32_t hz, bool rx, uint32_t &word)
{
	return radio_r0(hz, rx ? 1 : 0, &word) != 0;
}

bool boardBandVhf()
{
	return radio_band_vhf() != 0;
}

/* ------------------------------------------------------ mode offsets */

/* MMDVM_SET_OFFSETS (0x0E), as the WPSD MMDVM_HS ("ModeOffsets" in the
 * description): an RX and a TX offset in Hz per mode, added to SET_FREQ's
 * frequencies while that mode is on. Six pairs of signed 16-bit LE, RX
 * then TX: D-Star, DMR, YSF, P25, NXDN, M17, and optionally a seventh for
 * dPMR. Each at most 10 kHz. Kept until the next SET_OFFSETS. */
#define OFFSET_MAX 10000
static int16_t off_rx[9], off_tx[9];         /* by mode id, 1-8 */
static uint8_t off_gen;

uint8_t transportSetOffsets(const uint8_t* p, uint8_t n)
{
	static const uint8_t ids[7] = { 1, 2, 3, 4, 5, 7, 8 };
	int16_t rx[7], tx[7];
	uint8_t i, pairs;

	if (n < 24u)
		return 4;
	pairs = n >= 28u ? 7u : 6u;
	for (i = 0; i < pairs; i++) {
		rx[i] = (int16_t)(uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
		tx[i] = (int16_t)(uint16_t)(p[i * 4 + 2] | (p[i * 4 + 3] << 8));
		if (rx[i] > OFFSET_MAX || rx[i] < -OFFSET_MAX ||
		    tx[i] > OFFSET_MAX || tx[i] < -OFFSET_MAX)
			return 4;
	}
	/* dPMR runs on NXDN's plan: the same demodulator, deviation, filter
	 * and slicer, so the same correction. These offsets answer for the
	 * stick's own error, not the mode's, so there is nothing for the two
	 * to disagree about. A six-pair host does not carry dPMR's, which
	 * left it at zero, receiving uncorrected while every other mode was
	 * put right; it now follows NXDN. A host that sends the seventh
	 * pair still has the last word. */
	if (pairs == 6u) {
		rx[6] = rx[4];
		tx[6] = tx[4];
		pairs = 7u;
	}
	/* Every mode's shifted channel must be tunable (range, satellite
	 * sub-band), or the whole set is refused. */
	for (i = 0; i < pairs && modemRxHz() != 0u; i++) {
		uint32_t w;
		if (!radio_r0((uint32_t)((int32_t)modemRxHz() + rx[i]), 1, &w) ||
		    !radio_r0((uint32_t)((int32_t)modemTxHz() + tx[i]), 0, &w))
			return 4;
	}
	for (i = 0; i < pairs; i++) {
		off_rx[ids[i]] = rx[i];
		off_tx[ids[i]] = tx[i];
	}
	off_gen++;
	return 0;
}

/* SET_FREQ: offsets back to zero. A host that uses them (MMDVM-Host)
 * sends SET_OFFSETS after SET_FREQ; one that does not (MMDVMCal) then
 * gets exactly the frequency it asked for, not a previous host's. */
void transportFreqSet()
{
	uint8_t i;
	for (i = 0; i < 9; i++)
		off_rx[i] = off_tx[i] = 0;
	off_gen++;
}

/* ----------------------------------------------------------------- RF */

static uint16_t seen_gen = 0xFFFF;
static uint8_t seen_off_gen;
static uint8_t tuned_mode;
static const struct rf_plan *plan;
static struct rf_plan pocsag_plan = {
	RF_POCSAG_R3, 0x00000004u, 0x0000000Au, 0x0000000Du,
	RF_POCSAG_BITRATE, RF_POCSAG_DEV_HZ, 0, 0
};

static const struct rf_plan *plan_for(uint8_t mode, bool lowYSF)
{
	switch (mode) {
	case 1: return &rf_plans[RF_PLAN_DSTAR];
	case 2: return &rf_plans[RF_PLAN_DMR];
	case 3: return &rf_plans[lowYSF ? RF_PLAN_YSF_LOW : RF_PLAN_YSF];
	case 4: return &rf_plans[RF_PLAN_P25];
	case 5: return &rf_plans[RF_PLAN_NXDN];
	case 6: return &pocsag_plan;
	case 7: return &rf_plans[RF_PLAN_M17];
	/* dPMR: the NXDN 4800 physical layer (TS 102 658: 2400 symbols/s,
	 * +-350/+-1050 Hz), so NXDN's set. */
	case 8: return &rf_plans[RF_PLAN_NXDN];
	default: return 0;
	}
}

static void retune(void)
{
	seen_gen = modemRFGeneration();
	seen_off_gen = off_gen;
	plan = 0;
	if (!modemRxReady()) {
		radio_off();
		return;
	}
	tuned_mode = modemActiveMode();
	plan = plan_for(tuned_mode, modemLowYSF());
	if (!plan || !radio_rx(plan, (uint32_t)((int32_t)modemRxHz() +
						 off_rx[tuned_mode < 9u ? tuned_mode : 0u]))) {
		plan = 0;
		radio_off();
	}
}

static void tx_end(void)
{
	radio_tx_stop();
	txs = TXS_IDLE;
	tx_nbits = 0;
	tx_acc = 0;
}

static void tx_service(uint32_t now)
{
	switch (txs) {
	case TXS_IDLE:
		/* The protocol classes have queued a burst (preamble first). */
		if (!plan) {
			/* Nothing is tuned, so the burst cannot go out and
			 * nothing will take it off the ring. Drop it rather
			 * than keep it: transportBusy() counts queued bytes,
			 * so bytes that can never be sent would hold the modem
			 * busy for good, and the host's way back to idle runs
			 * through transportBusy() going false. The protocol
			 * class is left to finish into the same void, which
			 * takes one burst and then stops offering. */
			if (radio_tx_count() != 0u) {
				radio_tx_flush();
				tx_nbits = 0;
				tx_acc = 0;
			}
			return;
		}
		if (radio_tx_count() == 0u)
			return;
		if (!radio_tx_start((uint32_t)((int32_t)modemTxHz() +
					       off_tx[tuned_mode < 9u ? tuned_mode : 0u]),
				    plan->dev_hz, plan->txmod,
				    modemTxLevel(), (uint8_t)(modemRFPower() >> 2))) {
			fault = true;
			modemTxAbort();
			return;
		}
		tx_started = now;
		txs = TXS_ON;
		break;
	case TXS_ON:
		if (now - tx_started > TX_LIMIT_MS) {
			modemTxAbort();
			tx_end();
			break;
		}
		if (!modemTxPending() && radio_tx_count() == 0u) {
			if (tx_nbits) {         /* pad the last byte */
				while (tx_nbits)
					transportWrite(false);
			} else {
				txs = TXS_DRAIN;
			}
		}
		break;
	case TXS_DRAIN:
		if (modemTxPending())           /* more frames arrived */
			txs = TXS_ON;
		else if (radio_tx_drained())
			tx_end();
		break;
	}
}

static void rx_feed(void)
{
	int c, n = 64;
	uint8_t inv;

	if (!plan || txs != TXS_IDLE)
		return;
	/* Fixed, ignoring the host's RXInvert as MMDVM_HS does; D-Star is
	 * received as is (measured: data sync and header decode). */
	inv = (uint8_t)(plan->four ? 1u : 0u);
	while (n-- && (c = radio_rx_get()) >= 0) {
		uint8_t b = (uint8_t)c, i;
		for (i = 0; i < 8; i++, b <<= 1)
			modemRxBit((((b >> 7) & 1u) ^ inv) != 0);
	}
}

/* ------------------------------------------------------------ idle scan */

/* With several modes enabled and no mode set, listen to each in turn
 * (DMR twice as long), as DVMEGA-Multimode and MMDVM_HS do. */
static uint32_t scan_since;
static uint8_t scan_last;
static bool scan_running;

static void scan_tick(uint32_t now)
{
	uint8_t active, next, i;

	/* No host polling: nothing to scan for (USB stick, not standalone). */
	if (!host_live || !modemCanScan()) {
		scan_running = false;
		return;
	}
	active = modemActiveMode();
	if (!scan_running || scan_last != active) {
		scan_since = now;
		scan_last = active;
		scan_running = true;
		if (active)
			return;
	} else if (active && now - scan_since < (active == 2 ? 400u : 200u)) {
		return;
	}
	next = active;
	/* 1-5, 7 (M17), 8 (dPMR); 6 (POCSAG) transmits only. */
	for (i = 0; i < 7; i++) {
		next = next == 8 ? 1 : next == 5 ? 7 : (uint8_t)(next + 1);
		uint8_t mask = (uint8_t)(1u << (next - 1));
		if (modemEnabled() & mask) {
			scan_since = now;
			if (next == active)
				return;
			scan_last = next;
			modemScanSelect(next);
			return;
		}
	}
}

/* ----------------------------------------------------- host input */

/* The stock framing 71 FE 39 1D 0B 00 (command 11): back to the vendor
 * bootloader, as the stock firmware does; dv4flash relies on it. */
static const uint8_t stock_hdr[4] = { 0x71, 0xFE, 0x39, 0x1D };
static uint8_t stock_pos, stock_cmd;

static void stock_byte(uint8_t c)
{
	if (stock_pos < 4) {
		if (c == stock_hdr[stock_pos])
			stock_pos++;
		else
			stock_pos = (c == stock_hdr[0]) ? 1 : 0;
		return;
	}
	if (stock_pos == 4) {
		stock_cmd = c;
		stock_pos = 5;
		return;
	}
	stock_pos = 0;
	if (stock_cmd == 11 && c == 0) {
		radio_off();
		delay_ms(20);
		bootloader_request();
	}
}

static uint32_t parse_last;
static bool parse_active;

/* ------------------------------------------------------ AFC measure */

/* While a stream is decoded, the AFC readback every 5 ms (datasheet:
 * frequency readback = AFC_READBACK x DEMOD_CLK / 2^18, 100 kHz when the
 * signal is on the channel). The chip AFC stays off: this only reads.
 * DMR from a radio is 30 ms bursts with gaps: only samples taken with a
 * carrier present are kept (see the test below; RSSI readback DB10:7
 * gain code, DB6:0 level in 0.5 dB steps). Result per over: mean, Hz. */
static uint32_t afc_next;
static uint8_t afc_idle_lvl = 0x7F;
static uint8_t afc_idle_gain = 0xFF;
#ifdef DV4MINI_DEBUG
static bool afc_in_over;
static int32_t afc_sum;          /* readback - nominal, in steps */
static uint32_t afc_n, afc_all;
static int32_t last_afc_hz;
static uint32_t last_afc_n, last_afc_all;
#endif

static uint16_t rssi_minus_dbm(uint16_t rb);

/* The latest RSSI, as MMDVM_HS sends it after each received frame
 * (130 - (code + gain correction) / 2, i.e. -dBm): afc_poll reads it every
 * 5 ms while receiving, so it is at most 5 ms old when a frame goes out. */
static uint16_t rssi_last;

/* DMR is TDMA: the radio transmits a 30 ms burst every 60 ms, so a
 * reading at a fixed rate lands in the gaps or on the ramps as often as
 * in the burst. The DMR receiver calls this at the sync word, the middle
 * of the burst, and its frames carry that reading. */
static uint16_t rssi_burst;

void transportRssiSample(void)
{
	uint16_t rb;
	if (radio_rssi(&rb))
		rssi_burst = rssi_minus_dbm(rb);
}

uint16_t transportRssi(void)
{
	return modemActiveMode() == 2 && rssi_burst ? rssi_burst : rssi_last;
}

static void afc_poll(uint32_t now)
{
	uint16_t afc, rssi;
	uint32_t demod = radio_demod_hz();
#ifdef DV4MINI_DEBUG
	uint32_t nominal;
#endif
	bool dec = modemDecoded();

	if (txs != TXS_IDLE || !plan || !demod || modemCalState())
		return;
	if (now - afc_next >= 0x80000000u)    /* before afc_next */
		return;
	afc_next = now + 5u;
	if (!radio_readbacks(&afc, &rssi))
		return;
	rssi_last = rssi_minus_dbm(rssi);
#ifdef DV4MINI_DEBUG
	nominal = (uint32_t)((100000ull << 18) / demod);
#endif
	if (!dec) {
#ifdef DV4MINI_DEBUG
		if (afc_in_over) {
			last_afc_n = afc_n;
			last_afc_all = afc_all;
			last_afc_hz = afc_n ? (int32_t)(((int64_t)afc_sum * demod /
					afc_n) >> 18) : 0;
			afc_in_over = false;
		}
#endif
		afc_idle_lvl = (uint8_t)(rssi & 0x7Fu);
		afc_idle_gain = (uint8_t)((rssi >> 7) & 0xFu);
		return;
	}
#ifdef DV4MINI_DEBUG
	if (!afc_in_over) {
		afc_in_over = true;
		afc_sum = 0;
		afc_n = afc_all = 0;
	}
	afc_all++;
	/* Carrier present: the AGC has changed gain from its idle setting,
	 * or (gain unchanged) the level is 10 dB over the idle level. */
	if (((rssi >> 7) & 0xFu) != afc_idle_gain ||
	    (rssi & 0x7Fu) >= (uint32_t)afc_idle_lvl + 20u) {
		afc_sum += (int32_t)afc - (int32_t)nominal;
		afc_n++;
	}
#endif
}

#ifdef DV4MINI_DEBUG
static uint32_t put_dec(uint8_t *b, uint32_t n, int32_t v)
{
	char t[12];
	int i = 0;
	uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
	if (v < 0 && n < 250u)
		b[n++] = '-';
	do {
		t[i++] = (char)('0' + u % 10u);
		u /= 10u;
	} while (u);
	while (i && n < 250u)
		b[n++] = (uint8_t)t[--i];
	return n;
}
#endif

/* --------------------------------------------------- MMDVMCal reports */

/* RSSI calibration (state 96): every 100 ms an RSSI readback, as input
 * power (datasheet: -130 dBm + (readback code + Table 15 gain mode
 * correction) x 0.5), reported as MMDVM_HS does: 130 - that, i.e. -dBm,
 * max/min/average of six in MMDVM_RSSI_DATA (0x09). Interrupt counter
 * (state 100): the received data clock in bits per second and the SPI
 * overruns, once a second, as a DEBUG3 frame. */
static uint32_t cal_next;
static uint16_t cal_max, cal_min = 0xFFFF;
static uint32_t cal_sum, cal_n, cal_rx_last;

static uint16_t rssi_minus_dbm(uint16_t rb)
{
	uint32_t code = rb & 0x7Fu, corr;
	switch ((rb >> 7) & 0xFu) {
	case 0xA: corr = 0; break;      /* LNA H, filter H */
	case 0x6: corr = 24; break;     /* M, H */
	case 0x5: corr = 38; break;     /* M, M */
	case 0x4: corr = 58; break;     /* M, L */
	case 0x0: corr = 86; break;     /* L, L */
	default:  corr = 0; break;
	}
	return (uint16_t)(130u - (code + corr) / 2u);
}

static void cal_poll(uint32_t now)
{
	uint8_t st = modemCalState(), f[13];
	uint16_t afc, rb, v;
	uint32_t rx_bytes, overruns;

	if (st != 96 && st != 100) {
		radio_counts(&cal_rx_last, &overruns);  /* counter baseline */
		cal_n = cal_sum = 0;
		cal_max = 0;
		cal_min = 0xFFFF;
		return;
	}
	if (now - cal_next >= 0x80000000u)
		return;
	if (st == 96) {
		cal_next = now + 100u;
		if (!radio_readbacks(&afc, &rb))
			return;
		v = rssi_minus_dbm(rb);
		if (v > cal_max) cal_max = v;
		if (v < cal_min) cal_min = v;
		cal_sum += v;
		if (++cal_n < 6u)
			return;
		v = (uint16_t)(cal_sum / 6u);
		f[0] = 0xE0; f[1] = 9; f[2] = 0x09;
		f[3] = (uint8_t)(cal_max >> 8); f[4] = (uint8_t)cal_max;
		f[5] = (uint8_t)(cal_min >> 8); f[6] = (uint8_t)cal_min;
		f[7] = (uint8_t)(v >> 8); f[8] = (uint8_t)v;
		for (rb = 0; rb < 9; rb++)
			modemOutput(f[rb]);
		cal_n = cal_sum = 0;
		cal_max = 0;
		cal_min = 0xFFFF;
	} else {
		static const char txt[] = "RX bits/s, SPI overruns:";
		uint32_t i, bits;
		cal_next = now + 1000u;
		radio_counts(&rx_bytes, &overruns);
		bits = (rx_bytes - cal_rx_last) * 8u;
		cal_rx_last = rx_bytes;
		modemOutput(0xE0);
		modemOutput((uint8_t)(3u + sizeof(txt) - 1u + 4u));
		modemOutput(0xF3);
		for (i = 0; i < sizeof(txt) - 1u; i++)
			modemOutput((uint8_t)txt[i]);
		if (bits > 0x7FFFu)
			bits = 0x7FFFu;
		modemOutput((uint8_t)(bits >> 8));
		modemOutput((uint8_t)bits);
		modemOutput((uint8_t)(overruns >> 8));
		modemOutput((uint8_t)overruns);
	}
}

/* ------------------------------------------------- diagnostics (debug) */

#ifdef DV4MINI_DEBUG

static uint32_t reset_cause;

static uint32_t put_str(uint8_t *b, uint32_t n, const char *s)
{
	while (*s && n < 250u)
		b[n++] = (uint8_t)*s++;
	return n;
}

static uint32_t put_hex(uint8_t *b, uint32_t n, uint32_t v, int digits)
{
	static const char hexd[] = "0123456789abcdef";
	while (digits-- && n < 250u)
		b[n++] = (uint8_t)hexd[(v >> (4 * digits)) & 0xFu];
	return n;
}

/* Command 0xF1: text reply E0 len F1 "..." with the board state. */
void transportDiagnostics()
{
	uint8_t b[252];
	uint32_t n = 3, i;
	struct radio_diag d;

	radio_diag(&d);
	n = put_str(b, n, "rc=");
	n = put_hex(b, n, reset_cause, 2);
	if (g_fault.magic == FAULT_MAGIC) {
		n = put_str(b, n, " fault=");
		n = put_hex(b, n, g_fault.offset, 3);
		n = put_str(b, n, "@");
		n = put_hex(b, n, g_fault.pc, 8);
	}
	n = put_str(b, n, " mode=");
	n = put_hex(b, n, modemActiveMode(), 1);
	n = put_str(b, n, " st=");
	n = put_hex(b, n, d.state, 1);
	n = put_str(b, n, " lock=");
	n = put_hex(b, n, d.lock, 1);
	n = put_str(b, n, " rssi=");
	n = put_hex(b, n, d.rssi_raw, 4);
	n = put_str(b, n, " rx=");
	n = put_hex(b, n, d.rx_bytes, 8);
	n = put_str(b, n, " drop=");
	n = put_hex(b, n, d.rx_drops, 4);
	n = put_str(b, n, " tx=");
	n = put_hex(b, n, d.tx_bytes, 8);
	n = put_str(b, n, " und=");
	n = put_hex(b, n, d.tx_underruns, 4);
	n = put_str(b, n, " ovr=");
	n = put_hex(b, n, d.overruns, 4);
	n = put_str(b, n, " late=");
	n = put_hex(b, n, d.late, 2);
	n = put_str(b, n, " afc=");
	n = put_dec(b, n, last_afc_hz);
	n = put_str(b, n, "Hz/");
	n = put_dec(b, n, (int32_t)last_afc_n);
	n = put_str(b, n, "/");
	n = put_dec(b, n, (int32_t)last_afc_all);
	n = put_str(b, n, " il=");
	n = put_hex(b, n, afc_idle_lvl, 2);
	n = put_str(b, n, "/");
	n = put_hex(b, n, afc_idle_gain, 1);
	n = put_str(b, n, " usbdrop=");
	n = put_hex(b, n, usb_tx_dropped() + out_drops, 4);
	n = put_str(b, n, " host=");
	n = put_hex(b, n, host_live ? 1u : 0u, 1);
	n = put_str(b, n, "/");
	n = put_hex(b, n, host_losses, 4);
	n = put_str(b, n, " fault=");
	n = put_hex(b, n, fault ? 1u : 0u, 1);
	b[0] = 0xE0;
	b[1] = (uint8_t)n;
	b[2] = 0xF1;
	for (i = 0; i < n; i++)
		modemOutput(b[i]);
}

/* Command 0xF2: the Rx/Tx switch timing and live CLKOUT edges. */
void transportDiagnostics2()
{
	uint8_t b[252];
	uint32_t n = 3, i;
	struct radio_diag d;

	radio_diag(&d);
	n = put_str(b, n, "sw=");
	n = put_hex(b, n, d.shift_cyc, 4);
	n = put_str(b, n, "/");
	n = put_hex(b, n, d.bit_cyc, 4);
	for (i = 0; i < 2; i++) {
		uint32_t j;
		n = put_str(b, n, i ? " RT=" : " TR=");
		n = put_hex(b, n, d.entry[i], 1);
		n = put_str(b, n, ":");
		n = put_hex(b, n, d.wait[i], 4);
		n = put_str(b, n, ":");
		for (j = 0; j < 6; j++) {
			n = put_hex(b, n, d.edge[i][j], 4);
			n = put_str(b, n, j < 5 ? "," : "");
		}
	}

	n = put_str(b, n, " clk=");
	for (i = 0; i < 12; i++) {
		n = put_hex(b, n, d.clk[i], 4);
		n = put_str(b, n, i < 11 ? "," : "");
	}
	b[0] = 0xE0;
	b[1] = (uint8_t)n;
	b[2] = 0xF2;
	for (i = 0; i < n; i++)
		modemOutput(b[i]);
}
#endif

/* ---------------------------------------------------------------- API */

extern "C" void board_init(uint32_t rcause)
{
#ifdef DV4MINI_DEBUG
	reset_cause = rcause;
#else
	(void)rcause;
#endif
	radio_init();
}

extern "C" void board_poll(void)
{
	uint32_t now = millis();
	int c;

	if (host_live && now - host_since >= HOST_TIMEOUT_MS) {
		host_live = false;
#ifdef DV4MINI_DEBUG
		host_losses++;
#endif
		if (txs != TXS_IDLE)
			tx_end();
		modemHostLost();
		fault = false;
	}

	while ((c = usb_getc()) >= 0) {
		stock_byte((uint8_t)c);
		modemFeed((uint8_t)c);
		if (modemProtocol() != 0)   /* a valid host frame arrived */
			failsafe_ok();
		parse_last = now;
		parse_active = true;
		out_flush();
	}
	if (parse_active && now - parse_last >= 200u) {
		modemResetParser();
		parse_active = false;
	}

	if (txs == TXS_IDLE && (seen_gen != modemRFGeneration() ||
				 seen_off_gen != off_gen))
		retune();
	if (txs == TXS_IDLE)
		scan_tick(now);
	if (txs == TXS_IDLE && (seen_gen != modemRFGeneration() ||
				 seen_off_gen != off_gen))
		retune();

	rx_feed();
	afc_poll(now);
	cal_poll(now);
	tx_four = plan ? plan->four != 0 : false;
	modemTick();
	tx_service(now);
	/* Unsolicited output (decoded RF) only while a host is polling:
	 * otherwise it would sit in the USB queue for the next opener. */
	if (!host_live)
		out_len = 0;
	out_flush();
}

extern "C" int board_tx_active(void)
{
	return txs != TXS_IDLE;
}

/* The mode the LED shows: transmitting, the mode on air; otherwise the
 * mode the host holds (0 while idle or scanning). */
extern "C" int board_led_mode(void)
{
	return txs != TXS_IDLE ? modemActiveMode() : modemHostMode();
}

/* The mode the scan is listening for (0 when not scanning). */
extern "C" int board_led_scan(void)
{
	return modemHostMode() == 0 ? modemActiveMode() : 0;
}

uint8_t transportSetLights(const uint8_t *p, uint8_t n)
{
	return lights_set(p, n);
}

extern "C" int board_decoding(void)
{
	return modemDecoded() ? 1 : 0;
}

extern "C" int board_host_live(void)
{
	return host_live ? 1 : 0;
}
