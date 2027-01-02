/*
 * DV4mini radio: ADF7021 per-mode set-up (rf_plan.h, derived from the
 * datasheet by tools/rfplan.py) and the SPI0 slave data path.
 *
 * The stick came in two variants, 70 cm and 2 m, told apart at run time
 * (radio_band_vhf) and both served by this one image.
 *
 * Fixed words, ADF7021 datasheet Rev. D:
 *   R1 0x00575041  70 cm: R counter 4 (PFD 3.6864 MHz), CP 1.5 mA, XOSC
 *                  on, internal-inductor VCO, VCO_BIAS 10, RF divide-by-2:
 *                  what MMDVM_HS uses as well.
 *                  The board's loop filter is sized for it: R 1 with
 *                  2.1 mA cost 18 dB of received signal.
 *   R1 0x021F5041  2 m: the same R counter and divider, but the external-
 *                  inductor VCO (DB25) and VCO_BIAS 3, which the datasheet
 *                  calls for below the internal VCO's range.
 *   R5 0x000024F5  IF filter divider 295 (XTAL/295 = 50 kHz), starts cal.
 *   R6             IF fine calibration setup, ADF7021-N only (see
 *                  r6_for): 0.5 kHz of 100 kHz against coarse
 *                  calibration's 2.5 kHz, Rev. D Table 21.
 *   R9 0x100231E9  AGC auto (thresholds 30/70), mixer high linearity.
 *   R15 0x000E000F CLK mux 7 (TxRxCLK on CLKOUT): SPI mode with R0 DB28.
 * R0: UART/SPI mode, MUXOUT digital lock detect (on PA06), TR bit, LO =
 * RF - 100 kHz in receive (datasheet: IF 100 kHz, LO below the channel).
 * R2 (transmit): PA ramp 7 (4 codes/bit, slowest, least splatter), PA
 * bias 9 uA (the recommended default), deviation from dev_hz.
 *
 * Copyright (C) 2026 MW0MWZ
 * Copyright (C) 2026 Steve Zingman N4IRS (ADF7021-N identification and
 * its IF fine calibration tones)
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "uc3b.h"
#include "system.h"
#include "adf7021.h"
#include "radio.h"

extern char _evba[];
extern char _irq_spi0[];

/* ---------------------------------------------------------------- SPI0 */

#define SPI0_BASE     0xFFFF2400u
#define SPI_CR        REG32(SPI0_BASE + 0x00)
#define SPI_MR        REG32(SPI0_BASE + 0x04)
#define SPI_RDR       REG32(SPI0_BASE + 0x08)
#define SPI_TDR       REG32(SPI0_BASE + 0x0C)
#define SPI_SR        REG32(SPI0_BASE + 0x10)
#define SPI_IER       REG32(SPI0_BASE + 0x14)
#define SPI_IDR       REG32(SPI0_BASE + 0x18)
#define SPI_CSR0      REG32(SPI0_BASE + 0x30)

#define SPI_CR_SPIEN   (1u << 0)
#define SPI_CR_SWRST   (1u << 7)
#define SPI_MR_MODFDIS (1u << 4)
#define SPI_SR_RDRF    (1u << 0)
#define SPI_SR_OVRES   (1u << 3)
#define SPI_CSR_CPOL   (1u << 0)
#define SPI_CSR_NCPHA  (1u << 1)

#define PIN_NPCS0 16                 /* function A; tied low on the board */
#define PIN_SCK   17                 /* function C, from ADF7021 CLKOUT */
#define PIN_MISO  28                 /* function C, to ADF7021 TxRxCLK */
#define PIN_MOSI  29                 /* function C, from ADF7021 TxRxDATA */
#define PIN_MUX   6                  /* ADF7021 MUXOUT */
#define FUNC_C    ((1u << PIN_SCK) | (1u << PIN_MISO) | (1u << PIN_MOSI))

/* Rings: indices wrap by compare, never by mask (see project notes on
 * GCC 4.4.7 AVR32 and narrow-index masks). */
#define RX_RING 512u
#define TX_RING 1536u

static uint8_t rx_buf[RX_RING];
static volatile uint32_t rx_head, rx_tail;
static uint8_t tx_buf[TX_RING];
static volatile uint32_t tx_head, tx_tail;
static volatile uint8_t  tx_on;
static volatile uint32_t tx_idle;            /* idle bytes sent in a row */
static volatile uint32_t st_rx, st_drop, st_tx, st_under, st_ovr, st_late;

/* Rx<->Tx switch timed to the data clock (datasheet Figures 6 and 7):
 * the R0 word is shifted in during one byte, and latched in the next
 * byte's interrupt, after the CLKOUT falling edge that starts the byte:
 *   Rx->Tx: 5 ns < t11 < 1/4 bit after the falling edge; the first bit
 *           fetched is then a symbol MSB, so 4FSK dibits stay aligned to
 *           our bytes (bits 7-6, 5-4, ...).
 *   Tx->Rx: t14 > 1/4 bit after the falling edge and t15 > 1/4 bit
 *           before the next rising edge: latch at 3/8 bit. */
enum { SW_NONE, SW_SHIFT, SW_LATCH };
static volatile uint8_t  sw_req;
static volatile uint8_t  sw_to_tx;
static uint32_t sw_word;
static uint32_t sw_bit_cycles;              /* CPU cycles per data bit */
static volatile uint32_t sw_shift_cyc;
/* Per direction (0 Tx->Rx, 1 Rx->Tx): CLKOUT level at entry, cycles to
 * the falling edge, and the edges seen (cycles from entry, bit 0 = new
 * level). Diagnostics for the datasheet timing. */
#define SW_EDGES 6
static volatile uint32_t sw_entry_lvl[2], sw_wait[2], sw_edge[2][SW_EDGES];

enum { ST_OFF, ST_RX, ST_TX };
static uint8_t state;
static uint32_t rx_r0;
static uint32_t tx_r2;
static uint32_t rx_r1, tx_r1;
static int part_is_n = -1;          /* -1 unread, 0 ADF7021, 1 ADF7021-N */
static uint32_t cur_bitrate;
static uint32_t cur_r3;

#define PIN_SCK_MASK (1u << 17)

static void sw_latch(void)
{
	uint32_t t0 = cpu_count(), bit = sw_bit_cycles, t, at = 0;
	uint32_t lvl, now, k = 0, dir = sw_to_tx ? 1u : 0u;
	uint8_t phase = 0;                  /* 0 wait fall, 1 wait 3/8, 2 done */

	/* RDRF came on the 8th rising edge: CLKOUT is high for half a bit,
	 * then falls at the byte boundary. */
	lvl = GPIO_PVR(0) & PIN_SCK_MASK;
	if (!lvl)
		st_late++;                  /* already low: latency too long */
	sw_entry_lvl[dir] = lvl ? 1u : 0u;
	for (;;) {
		now = GPIO_PVR(0) & PIN_SCK_MASK;
		t = cpu_count() - t0;
		if (now != lvl) {
			if (k < SW_EDGES)
				sw_edge[dir][k++] = (t & ~1u) | (now ? 1u : 0u);
			lvl = now;
		}
		if (phase == 0 && (!now || t >= bit)) {
			sw_wait[dir] = t;
			if (sw_to_tx) {
				adf_latch();        /* t11: within 1/4 bit of the fall */
				phase = 2;
			} else {
				at = t + (bit * 3u) / 8u;   /* t14, t15 */
				phase = 1;
			}
		} else if (phase == 1 && t >= at) {
			adf_latch();
			phase = 2;
		}
		if (phase == 2)
			break;
	}
	while (k < SW_EDGES)
		sw_edge[dir][k++] = 0;
	tx_on = sw_to_tx;
	tx_idle = 0;
	sw_req = SW_NONE;
}

void spi0_isr(void)
{
	uint32_t sr = SPI_SR;               /* reading SR clears OVRES */
	uint8_t b;

	if (sr & SPI_SR_OVRES)
		st_ovr++;
	if (!(sr & SPI_SR_RDRF))
		return;
	b = (uint8_t)SPI_RDR;
	if (sw_req == SW_LATCH)
		sw_latch();
	else if (sw_req == SW_SHIFT) {
		uint32_t t0 = cpu_count();
		adf_shift(sw_word);
		sw_shift_cyc = cpu_count() - t0;
		sw_req = SW_LATCH;
	}
	if (tx_on) {
		uint32_t t = tx_tail;
		if (t != tx_head) {
			SPI_TDR = tx_buf[t];
			tx_tail = (t + 1u == TX_RING) ? 0u : t + 1u;
			tx_idle = 0;
			st_tx++;
		} else {
			SPI_TDR = 0x00;
			if (tx_idle++ == 0)
				st_under++;
		}
	} else {
		uint32_t h = rx_head, n = (h + 1u == RX_RING) ? 0u : h + 1u;
		if (n != rx_tail) {
			rx_buf[h] = b;
			rx_head = n;
			st_rx++;
		} else {
			st_drop++;
		}
	}
}

static void spi_stop(void)
{
	SPI_IDR = 0xFFFFFFFFu;
	(void)SPI_RDR;
	SPI_CR = SPI_CR_SWRST;              /* errata: disable does not work */
}

static void spi_start(void)
{
	spi_stop();
	SPI_MR = 0x000F0000u | SPI_MR_MODFDIS;          /* slave */
	SPI_CSR0 = SPI_CSR_NCPHA;                       /* mode 0, 8 bits */
	/* Errata: false RXREADY in slave mode when enabling. */
	SPI_CR = SPI_CR_SPIEN;
	SPI_CSR0 = SPI_CSR_NCPHA | SPI_CSR_CPOL;
	SPI_CSR0 = SPI_CSR_NCPHA;
	(void)SPI_RDR;
	(void)SPI_SR;
	SPI_TDR = 0x00;
	INTC_IPR(IRQ_GROUP_SPI0) = INTC_INTLEVEL(1) |
				   (uint32_t)(_irq_spi0 - _evba);
	SPI_IER = SPI_SR_RDRF;
}

/* Hand R0 to the interrupt and wait for the latch (two bytes). The ADF
 * bus is the interrupt's until then: nothing else may use it. */
static int sw_r0(uint32_t word, int to_tx)
{
	uint32_t t0 = millis();

	sw_word = word;
	sw_to_tx = (uint8_t)to_tx;
	sw_req = SW_SHIFT;
	while (sw_req != SW_NONE) {
		if (millis() - t0 > 20u) {  /* no data clock: latch now */
			cpu_irq_disable();
			if (sw_req == SW_SHIFT)
				adf_shift(word);
			adf_latch();
			tx_on = (uint8_t)to_tx;
			sw_req = SW_NONE;
			st_late++;
			cpu_irq_enable();
			return 0;
		}
	}
	return 1;
}

/* ---------------------------------------------------------------- ADF */

#define XTAL_HZ        14745600u
#define PFD_HALF       (XTAL_HZ / 8u)   /* R = 4, PFD 3.6864 MHz, RF/2 */
#define IF_HZ          100000u

/* ----------------------------------------------------------- 70 cm */

#define UHF_VCO_MIN_HZ 431000000u    /* RF range, Table 1 / Table 9 */
#define UHF_VCO_MAX_HZ 475000000u
/* The range applies to the VCO: the LO in receive (100 kHz under the
 * channel), the RF in transmit. Measured on the stick (2026-12-10, DMR
 * receive, PLL lock over 30 s): LO 430.900 MHz unlocked 5 of 15
 * samples, LO 431.000 MHz 4 of 15, LO 431.100 MHz and above 15 of 15.
 * So the VCO is kept at 431.100 MHz or more, 100 kHz inside the
 * datasheet's edge: receive channels from 431.200 MHz, transmit from
 * 431.100 MHz. Checked on the frequency actually tuned, offsets
 * included. */
#define UHF_TX_MIN_HZ  431100000u
#define UHF_LO_MIN_HZ  UHF_TX_MIN_HZ
#define VCO_ADJ_HZ     450000000u    /* Table 9: VCO_ADJUST 11 from here */
/* Satellite sub-band 435-438 MHz (ISS etc.), refused as MMDVM_HS does
 * (IO.h BAN2). */
#define UHF_SAT_MIN_HZ 435000000u
#define UHF_SAT_MAX_HZ 438000000u
/* 450 MHz is the highest 70 cm frequency any country allocates to
 * amateurs: receive and transmit channels above it are refused, although
 * the chip tunes to 471.86 MHz. The Japan build (JAPAN=1) stops at
 * 440 MHz, the top of its 430-440 MHz allocation. */
#ifdef DV4MINI_JAPAN
#define UHF_MAX_HZ     440000000u
#else
#define UHF_MAX_HZ     450000000u
#endif

/* ------------------------------------------------------------- 2 m */

/* The 2 m board's external-inductor VCO. This firmware keeps to the
 * amateur allocation rather than to whatever the inductor would
 * reach: 144.000-148.000 MHz, receive and
 * transmit alike, with the receive LO 100 kHz under the channel as on
 * 70 cm. The Japan build (JAPAN=1) stops at 146.000 MHz, the top of its
 * 144-146 MHz allocation. */
#define VHF_MIN_HZ     144000000u
#define VHF_TX_MIN_HZ  VHF_MIN_HZ
#define VHF_LO_MIN_HZ  (VHF_MIN_HZ - IF_HZ)
/* Satellite sub-band 145.800-146.000 MHz, refused as MMDVM_HS does
 * (IO.h BAN1). In the Japan build it takes the top of the band, which
 * leaves 144.000-145.800 MHz. */
#define VHF_SAT_MIN_HZ 145800000u
#define VHF_SAT_MAX_HZ 146000000u
#ifdef DV4MINI_JAPAN
#define VHF_MAX_HZ     146000000u
#else
#define VHF_MAX_HZ     148000000u
#endif
#define VHF_VCO_MAX_HZ VHF_MAX_HZ

/* ------------------------------------------------------------ band */

/* The DV4mini shipped as a 70 cm stick and a 2 m stick. They differ in
 * the ADF7021's VCO: the 2 m board carries the external inductor the chip
 * needs below its internal 862-956 MHz VCO band (R1 DB25), and each
 * board's filtering and matching suit its own band, so neither can work
 * the other's.
 *
 * Which one this is comes from a factory byte the vendor bootloader holds
 * at 0x800007F0: bit 7 set is believed to mark a 2 m board. Reading it
 * wrong cannot harm the stick - the synthesiser simply will not lock on
 * the other band's frequencies.
 *
 * The byte is safe to rely on. It lives in flash page 3, inside the
 * vendor bootloader's own 0x80000000-0x80003FFF, which the bootloader
 * executes from and so cannot erase; bootloader_request() writes page 127
 * and nothing else, and dv4flash refuses to feed the bootloader any page
 * below 0x80004000. So it survives flashing, reflashing and going back to
 * stock. */
#define UNIT_BAND_BYTE (*(const volatile uint8_t *)0x800007F0u)
#define UNIT_BAND_VHF  0x80u

int radio_band_vhf(void)
{
	return (UNIT_BAND_BYTE & UNIT_BAND_VHF) != 0u;
}

#define R0_UART_SPI    (1u << 28)
#define R0_RX          (1u << 27)
#define R0_MUX_LOCK    (2u << 29)

#define R1_UHF         0x00575041u   /* MMDVM_HS: R 4, CP 1.5 mA, VCO_BIAS 10 */
/* The 2 m board's VCO: the same R counter, charge pump and RF divider as
 * 70 cm, with the external-inductor VCO (DB25) and VCO_BIAS 3, which the
 * datasheet gives for an external inductor. VCO_ADJUST stays at 00. */
#define R1_VHF         0x021F5041u
#define R1_VCO_ADJ_HI  (3u << 23)    /* VCO_ADJUST 11: 450-470 MHz (70 cm) */
#define R5_IF_CAL      0x000024F5u

/* R6, IF fine calibration setup (Rev. D Register 6, Figure 68). Fine
 * calibration is enabled by R6_DB4 (IF_FINE_CAL) and then started by the
 * write to R5; R5 alone gives coarse calibration only, and a coarse pass
 * runs before the fine one either way. The chip must not be accessed
 * while calibration runs. DWELL is seven bits, DB27:21. */
#define R6_FINE_CAL    (1u << 4)
#define R6_LOWER(d)    ((uint32_t)(d) << 5)    /* IF_CAL_LOWER_TONE, DB12:5  */
#define R6_UPPER(d)    ((uint32_t)(d) << 13)   /* IF_CAL_UPPER_TONE, DB20:13 */
#define R6_DWELL(d)    ((uint32_t)(d) << 21)   /* IF_CAL_DWELL_TIME, DB27:21 */

/* Product code in the silicon revision readback, valid before any other
 * register is written: the ADF7021-N reads 0x211, revision 0x1
 * (ADF7021-N Rev. B, Silicon Revision Readback). */
#define ADF_PC_7021N   0x211u
/* R9: automatic AGC with the mixer in enhanced linearity (datasheet
 * Table 14 "Enhanced Linearity High Gain": LNA_MODE 0, MIXER_LINEARITY
 * 1; the AGC sets LNA and filter gain). Thresholds at the defaults 30/70.
 * User's choice (2026-12-10): the low gain manual mode lost about 13 dB
 * of sensitivity (one DMR over 4.8% BER, signal <10 dB over idle). */
#define R9_AGC         (9u | 30u << 4 | 70u << 11 | 0u << 18 | \
			1u << 28)                   /* 0x100231E9: auto AGC, mixer high linearity */
#define R10_AFC_ENABLE (1u << 4)
#define R15_SPI        0x000E000Fu

#define R2_PA_ENABLE   (1u << 7)
#define R2_RAMP_SLOW   (7u << 8)
#define R2_BIAS_9UA    (2u << 11)

/* R1 for the VCO frequency (the LO in receive, the RF in transmit). */
static uint32_t r1_for(uint32_t vco_hz)
{
	if (radio_band_vhf())
		return R1_VHF;
	return R1_UHF | (vco_hz >= VCO_ADJ_HZ ? R1_VCO_ADJ_HI : 0u);
}

int radio_r0(uint32_t hz, int rx, uint32_t *word)
{
	uint32_t lo = rx ? hz - IF_HZ : hz, n, rem, frac;
	uint32_t ch_max, sat_min, sat_max, tx_min, lo_min, vco_max;

	if (radio_band_vhf()) {
		ch_max  = VHF_MAX_HZ;
		sat_min = VHF_SAT_MIN_HZ;
		sat_max = VHF_SAT_MAX_HZ;
		tx_min  = VHF_TX_MIN_HZ;
		lo_min  = VHF_LO_MIN_HZ;
		vco_max = VHF_VCO_MAX_HZ;
	} else {
		ch_max  = UHF_MAX_HZ;
		sat_min = UHF_SAT_MIN_HZ;
		sat_max = UHF_SAT_MAX_HZ;
		tx_min  = UHF_TX_MIN_HZ;
		lo_min  = UHF_LO_MIN_HZ;
		vco_max = UHF_VCO_MAX_HZ;
	}

	if (hz >= sat_min && hz <= sat_max)
		return 0;
	if (hz > ch_max)
		return 0;

	if (rx ? (hz < IF_HZ || lo < lo_min || lo > vco_max)
	       : (hz < tx_min || hz > vco_max))
		return 0;
	n = lo / PFD_HALF;
	rem = lo % PFD_HALF;
	frac = (uint32_t)((((uint64_t)rem << 15) + PFD_HALF / 2u) / PFD_HALF);
	if (frac >= 32768u) {
		frac -= 32768u;
		n++;
	}
	/* INTEGER_N is R0 DB19:26 (8 bits): at PFD/2 = 1.8432 MHz that caps
	 * the VCO at 471.86 MHz, under the datasheet's 475 MHz. */
	if (n > 255u)
		return 0;
	*word = R0_MUX_LOCK | R0_UART_SPI | (rx ? R0_RX : 0u) |
		(n << 19) | (frac << 4);
	return 1;
}

static void ring_reset(void)
{
	cpu_irq_disable();
	rx_head = rx_tail = 0;
	tx_head = tx_tail = 0;
	tx_idle = 0;
	cpu_irq_enable();
}

void radio_init(void)
{
	adf_pins_init();
	GPIO_ODERC(0) = 1u << PIN_MUX;
	GPIO_GPERS(0) = 1u << PIN_MUX;
	GPIO_PMR0C(0) = FUNC_C | (1u << PIN_NPCS0);
	GPIO_PMR1S(0) = FUNC_C;
	GPIO_PMR1C(0) = 1u << PIN_NPCS0;
	GPIO_GPERC(0) = FUNC_C | (1u << PIN_NPCS0);
	state = ST_OFF;
}

void radio_off(void)
{
	tx_on = 0;
	spi_stop();
	sw_req = SW_NONE;
	adf_ce(0);
	ring_reset();
	state = ST_OFF;
}

/* Fine calibration setup for an ADF7021-N, or 0 for the plain ADF7021,
 * which keeps coarse calibration alone. *wait_ms is how long the
 * calibration then takes.
 *
 * Only the -N gets it. Rev. D asks for a fine calibration when
 * OBW + 2.5 kHz > IF_FILTER_BW ("When to Use a Fine Calibration"), which
 * the plain part's 12.5/18.75/25 kHz filters clear in every mode here.
 * The -N's are 9/13.5/18.5 kHz (ADF7021-N Rev. B, IF Filter Settings),
 * leaving far less room, and it tabulates its tones by bandwidth in
 * Table 22 rather than taking the plain part's single 65.8/131.5 kHz
 * pair. It also wants at least 800 us a tone against 500 us.
 *
 * Tone frequency is XTAL/(divide x 2); calibration is ten tone times of
 * IF_CAL_DWELL_TIME/SEQ_CLK each, SEQ_CLK being 100.3 kHz from R3 -- so
 * R3 is written before R6 and R5, as Figure 55 has it. */
/* The -N's IF filters are 9/13.5/18.5 kHz where the plain part's are
 * 12.5/18.75/25, so the same R4 code gives a narrower filter than the plans
 * were measured against. Carson's rule puts M17 at 9.6 kHz occupied, wider
 * than the 9 kHz filter its code selects, and D-Star, P25 and the low-
 * deviation YSF inside it only until the coarse calibration's 2.5 kHz is
 * added. So raise the code until the filter clears the signal plus that
 * 2.5 kHz, which is the test Table 21 sets for needing a fine calibration.
 *
 * Deviation and bit rate come from the plan, so retuning a mode or adding
 * one carries the choice with it. NXDN stays on 9 kHz: it occupies 4.5 kHz,
 * and the narrower filter rejects more of the adjacent channel. */
static uint32_t r4_for_n(const struct rf_plan *p)
{
	static const uint8_t bw[3] = { 90u, 135u, 185u };   /* x 100 Hz */
	uint32_t code = (p->r4 >> 30) & 3u;                 /* R4 DB31:30 */
	uint32_t peak, fm, need;

	peak = p->four ? (uint32_t)p->dev_hz * 3u : p->dev_hz;  /* outer symbol */
	fm   = p->four ? p->bitrate / 4u : p->bitrate / 2u;     /* half the baud */
	need = (2u * (peak + fm) + 2500u + 99u) / 100u;
	while (code < 2u && need > bw[code])
		code++;
	return (p->r4 & ~0xC0000000u) | (code << 30);
}

static uint32_t r6_for(uint32_t r4, uint32_t *wait_ms)
{
	uint32_t bw;

	if (part_is_n <= 0) {
		*wait_ms = 2u;                      /* >= 1 ms, coarse is 200 us */
		return 0u;
	}
	bw = (r4 >> 30) & 3u;                       /* IF bandwidth, R4 DB31:30 */
	/* Only the narrowest filter needs the fine pass. The coarse pass
	 * leaves up to 2.5 kHz of centre error, better than a quarter of a
	 * 9 kHz passband but a much smaller share of 13.5 or 18.5 kHz, and a
	 * filter trimmed that finely holds a carrier offset less well. The
	 * NXDN plan is the only one at 9 kHz, and dPMR shares it, so those
	 * two modes take the fine pass and the rest take the coarse one. */
	if (bw != 0u) {
		*wait_ms = 2u;                      /* >= 1 ms, coarse is 200 us */
		return 0u;
	}
	/* Table 22 asks for 78.1 and 116.3 kHz at 9 kHz. The tone is the
	 * sequencer clock over twice the divider, so these are the nearest
	 * the 14.7456 MHz crystal reaches. */
	/* The datasheet gives 8.2 ms typical, but the part signals the pass
	 * complete at 10 ms. delay_ms() only guarantees ms - 1, so 12 leaves
	 * a millisecond in hand. Nothing may touch the chip until it ends. */
	*wait_ms = 12u;                             /* >= 11 ms, measured 10 */
	return 6u | R6_FINE_CAL
		 | R6_LOWER(94u)                    /* 78.4 kHz */
		 | R6_UPPER(63u)                    /* 117.0 kHz */
		 | R6_DWELL(100u);                  /* 997 us a tone, over 800 */
}

int radio_rx(const struct rf_plan *p, uint32_t rx_hz)
{
	uint32_t r0, r4, r6, cal_ms;

	if (!radio_r0(rx_hz, 1, &r0))
		return 0;
	tx_on = 0;
	spi_stop();
	sw_req = SW_NONE;
	adf_ce(0);
	delay_ms(1);
	adf_ce(1);                          /* regulator ready, 10 us */
	delay_ms(1);                        /* crystal settling, 1 ms */
	if (part_is_n < 0)                  /* valid before any other write */
		part_is_n = (adf_readback(ADF_RB_SILICON) >> 4)
			    == ADF_PC_7021N;
	rx_r1 = r1_for(rx_hz - IF_HZ);
	adf_write(rx_r1);                   /* VCO on */
	delay_ms(1);                        /* VCO settling, 0.7 ms */
	adf_write(p->r3);                   /* Tx/Rx clocks */
	r4 = part_is_n > 0 ? r4_for_n(p) : p->r4;
	/* The IF bandwidth has to be set before the filter is calibrated: the
	 * calibration tones are chosen per bandwidth (Table 22), so calibrating
	 * at one bandwidth and receiving at another trims the wrong filter.
	 * R4 is written again below, where the receive sequence puts it, so the
	 * demodulator still starts after the PLL. */
	adf_write(r4);
	r6 = r6_for(r4, &cal_ms);
	if (r6)
		adf_write(r6);              /* fine calibration setup (-N) */
	adf_write(R5_IF_CAL);               /* starts the calibration */
	delay_ms(cal_ms);                   /* no chip access until it ends */
	adf_write(R9_AGC);
	adf_write(p->r13);
	adf_write(R15_SPI);
	adf_write(r0);                      /* PLL on, receive */
	delay_ms(1);                        /* PLL settling, 40 us */
	adf_write(r4);                      /* demodulator on */
	/* AFC per mode: never for 4FSK (user's rule; the plans already
	 * have it off, this makes sure). */
	adf_write(p->four ? p->r10 & ~R10_AFC_ENABLE : p->r10);
	rx_r0 = r0;
	cur_bitrate = p->bitrate;
	cur_r3 = p->r3;
	sw_bit_cycles = CPU_HZ / p->bitrate;
	ring_reset();
	spi_start();
	state = ST_RX;
	return 1;
}

int radio_tx_start(uint32_t tx_hz, uint16_t dev_hz, uint8_t mod,
		   uint8_t level, uint8_t pa)
{
	uint32_t r0, tfd;

	if (state != ST_RX || !radio_r0(tx_hz, 0, &r0))
		return 0;
	/* TFD = dev x level/128 / step, rounded. Datasheet R2 with RF/2:
	 * step = 0.5 x PFD / 2^16 = 0.5 x 3.6864 MHz / 65536 = 28.125 Hz
	 * (225/8); it follows the PFD (R1 R counter 4). */
	tfd = ((uint32_t)dev_hz * level * 8u + 225u * 64u) / (225u * 128u);
	/* TFD 0 is a carrier with no deviation: MMDVMCal's carrier mode (DMR
	 * calibration at TX level 0). */
	if (tfd > 511u || pa > 63u)
		return 0;
	/* Measured on the stick: after this latch CLKOUT stays low (no edge
	 * for 3 ms) until R2 is written; the first rising edge then fetches
	 * the MSB of the byte the SPI slave presents, so bytes and 4FSK
	 * dibits stay aligned, and the PA ramp-up (16 bits) overlaps the
	 * start of the preamble. */
	tx_r1 = r1_for(tx_hz);
	if (tx_r1 != rx_r1)                 /* VCO_ADJUST band change */
		adf_write(tx_r1);
	sw_r0(r0, 1);                       /* PLL to TX, timed to CLKOUT */
	delay_ms(1);                        /* PLL settling, 40 us */
	tx_r2 = 2u | ((uint32_t)mod << 4) | R2_PA_ENABLE | R2_RAMP_SLOW |
		R2_BIAS_9UA | ((uint32_t)pa << 13) | (tfd << 19);
	adf_write(tx_r2);
	state = ST_TX;
	return 1;
}

int radio_tx_drained(void)
{
	/* Empty ring and two idle bytes: the last data byte has left the
	 * SPI shift register. */
	return tx_head == tx_tail && tx_idle >= 2u;
}

void radio_tx_stop(void)
{
	uint32_t ramp_ms;

	if (state != ST_TX)
		return;
	/* PA off through PA_ENABLE only: it ramps down (datasheet, Register
	 * 2) while modulation, deviation and the data clock stay as they
	 * were. 63 codes at 4 codes per bit = 16 bits; allow 32. */
	adf_write(tx_r2 & ~R2_PA_ENABLE);
	ramp_ms = cur_bitrate ? (32000u + cur_bitrate - 1u) / cur_bitrate : 10u;
	delay_ms(ramp_ms + 1u);
	if (tx_idle)                        /* the closing idle run is normal */
		st_under--;
	if (tx_r1 != rx_r1)
		adf_write(rx_r1);
	sw_r0(rx_r0, 0);                    /* back to receive, timed */
	cpu_irq_disable();
	rx_head = rx_tail = 0;
	tx_head = tx_tail = 0;
	cpu_irq_enable();
	state = ST_RX;
}

int radio_transmitting(void)
{
	return state == ST_TX;
}

/* ---------------------------------------------------------------- rings */

uint32_t radio_rx_count(void)
{
	uint32_t h = rx_head, t = rx_tail;
	return h >= t ? h - t : h + RX_RING - t;
}

int radio_rx_get(void)
{
	uint32_t t = rx_tail;
	int b;
	if (t == rx_head)
		return -1;
	b = rx_buf[t];
	rx_tail = (t + 1u == RX_RING) ? 0u : t + 1u;
	return b;
}

uint32_t radio_tx_space(void)
{
	uint32_t h = tx_head, t = tx_tail;
	uint32_t used = h >= t ? h - t : h + TX_RING - t;
	return TX_RING - 1u - used;
}

uint32_t radio_tx_count(void)
{
	uint32_t h = tx_head, t = tx_tail;
	return h >= t ? h - t : h + TX_RING - t;
}

void radio_tx_put(uint8_t b)
{
	uint32_t h = tx_head, n = (h + 1u == TX_RING) ? 0u : h + 1u;
	if (n == tx_tail)
		return;                     /* caller checks the space */
	tx_buf[h] = b;
	tx_head = n;
}

/* Throw away whatever is queued for transmit. For the caller that has
 * found it can never send it: the SPI interrupt is the ring's consumer
 * and does not run while the transmitter is stopped, so the indices are
 * the main loop's alone, but they are reset with interrupts off for the
 * same reason ring_reset() does it. */
void radio_tx_flush(void)
{
	cpu_irq_disable();
	tx_head = tx_tail = 0;
	cpu_irq_enable();
}

#ifdef DV4MINI_DEBUG
/* Diagnostic: CLKOUT edges now, from the main loop (interrupts on). */
static void clk_sample(uint32_t *e, uint32_t n)
{
	uint32_t t0 = cpu_count(), lvl = GPIO_PVR(0) & PIN_SCK_MASK, k = 0, t;
	uint32_t lim = sw_bit_cycles ? sw_bit_cycles * 4u : CYCLES_PER_MS;

	while (k < n && (t = cpu_count() - t0) < lim) {
		uint32_t now = GPIO_PVR(0) & PIN_SCK_MASK;
		if (now != lvl) {
			e[k++] = (t & ~1u) | (now ? 1u : 0u);
			lvl = now;
		}
	}
	while (k < n)
		e[k++] = 0;
}
#endif

/* AFC and RSSI readbacks (receive only; main loop context). */
int radio_readbacks(uint16_t *afc, uint16_t *rssi)
{
	if (state != ST_RX || sw_req != SW_NONE)
		return 0;
	*afc = adf_readback(ADF_RB_AFC);
	*rssi = adf_readback(ADF_RB_RSSI);
	return 1;
}

/* One RSSI readback (receive only; main loop context). */
int radio_rssi(uint16_t *rssi)
{
	if (state != ST_RX || sw_req != SW_NONE)
		return 0;
	*rssi = adf_readback(ADF_RB_RSSI);
	return 1;
}

/* DEMOD_CLK of the receive plan, Hz (R3 DB9:6 divides the crystal). */
uint32_t radio_demod_hz(void)
{
	uint32_t div = (cur_r3 >> 6) & 0xFu;
	return div ? XTAL_HZ / div : 0u;
}

void radio_counts(uint32_t *rx_bytes, uint32_t *overruns)
{
	*rx_bytes = st_rx;
	*overruns = st_ovr;
}

#ifdef DV4MINI_DEBUG
void radio_diag(struct radio_diag *d)
{
	clk_sample(d->clk, 12);
	d->rx_bytes = st_rx;
	d->rx_drops = st_drop;
	d->tx_bytes = st_tx;
	d->tx_underruns = st_under;
	d->overruns = st_ovr;
	d->late = st_late;
	d->shift_cyc = sw_shift_cyc;
	for (int i = 0; i < 2; i++) {
		d->entry[i] = sw_entry_lvl[i];
		d->wait[i] = sw_wait[i];
		for (int j = 0; j < 6; j++)
			d->edge[i][j] = sw_edge[i][j];
	}
	d->bit_cyc = sw_bit_cycles;
	d->lock = (uint8_t)((GPIO_PVR(0) >> PIN_MUX) & 1u);
	d->state = state;
	d->rssi_raw = state == ST_RX ? adf_readback(ADF_RB_RSSI) : 0;
}
#endif
