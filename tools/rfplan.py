#!/usr/bin/env python3
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
"""Derive the ADF7021 per-mode register words from the datasheet formulas.

ADF7021 datasheet Rev. D. Board: 14.7456 MHz crystal, R counter 1,
RF divide-by-2, SPI data interface. These words are per mode, not per
band: the 70 cm and 2 m sticks differ only in R1's VCO, so the same
plans serve both.

Writes firmware/rf_plan.h. Every value carries its derivation, so a
change is a change to a mode parameter or to a formula, never a guess.

    python3 tools/rfplan.py > firmware/rf_plan.h
"""
import math

XTAL = 14745600
PFD = XTAL / 4                  # R counter 4 (R1 0x00575041), no doubler
DEV_STEP = 0.5 * PFD / 2**16    # R2: 0.5 x TFD x PFD / 2^16 (divide-by-2), Hz

K4FSK = [32, 31, 28, 27, 24, 23, 20, 19, 16, 15, 12, 11, 8, 7, 4, 3]

# Mode parameters from the air-interface standards.
#   kind: '2fsk' (GMSK/GFSK received with the 2FSK correlator) or '4fsk'
#   rate: symbol rate (4FSK) or data rate (2FSK), per second
#   inner/outer: deviation of the +-1 and +-3 symbols in Hz (2FSK: inner)
#   afc: chip AFC (project rule: on for D-Star only, offsets calibrated)
MODES = [
    # name     id  kind    rate  inner outer  tx_mod  afc  source
    ('DSTAR',   1, '2fsk', 4800, 1200, None,  'gfsk', True,
     'GMSK BT 0.5, 4800 bit/s, h 0.5: +-1200 Hz (JARL D-STAR)'),
    ('DMR',     2, '4fsk', 4800, 648, 1944,   'rc4fsk', False,
     'ETSI TS 102 361-1: +-648/+-1944 Hz'),
    ('YSF',     3, '4fsk', 4800, 900, 2700,   'rc4fsk', False,
     'C4FM 12.5 kHz: +-900/+-2700 Hz'),
    ('P25',     4, '4fsk', 4800, 600, 1800,   'rc4fsk', False,
     'TIA-102.BAAA C4FM: +-600/+-1800 Hz'),
    ('NXDN',    5, '4fsk', 2400, 350, 1050,   'rc4fsk', False,
     'NXDN 4800 bit/s (2400 symbol/s): +-350/+-1050 Hz'),
    ('M17',     7, '4fsk', 4800, 800, 2400,   'rc4fsk', False,
     'M17 spec: 4800 symbol/s, +-800/+-2400 Hz'),
    ('YSF_LOW', 8, '4fsk', 4800, 450, 1350,   'rc4fsk', False,
     'YSF low-deviation option: half the C4FM deviation'),
]
POCSAG = ('POCSAG', 6, 1200, 4500, 'POCSAG 1200 bit/s 2FSK: +-4500 Hz')

MOD_CODE = {'2fsk': 0, 'gfsk': 1, '4fsk': 3, 'rc4fsk': 7}
IFBW = {12500: 0, 18750: 1, 25000: 2}


def clocks(bitclk_rate, k):
    """Pick DEM_CLK_DIVIDE / CDR_CLK_DIVIDE: CDR_CLK = 32 x rate exactly,
    2 MHz <= DEMOD_CLK <= 15 MHz, DISCRIMINATOR_BW <= 660; the highest
    DEMOD_CLK that meets all three."""
    target = 32 * bitclk_rate
    for dem in range(1, 16):
        demod = XTAL / dem
        if not 2e6 <= demod <= 15e6:
            continue
        cdr = demod / target
        if abs(cdr - round(cdr)) > 1e-9 or not 1 <= round(cdr) <= 255:
            continue
        disc = round(demod * k / 400e3)
        if disc <= 660:
            return dem, int(round(cdr)), demod, disc
    raise SystemExit('no clock plan for rate %d K %d' % (bitclk_rate, k))


def r3(dem, cdr):
    bbos = 1          # XTAL/8 = 1.843 MHz (1-2 MHz)
    seq = 147         # XTAL/147 = 100.3 kHz (close to 100 kHz)
    agc = 10          # SEQ/10 = 10.03 kHz (close to 10 kHz)
    return 3 | bbos << 4 | dem << 6 | cdr << 10 | seq << 18 | agc << 26


def occupied_bw(kind, rate, outer):
    # Carson's rule estimate of the 99 % occupied bandwidth.
    return 2 * (outer + rate / 2)


def plan(m):
    name, mid, kind, rate, inner, outer, txmod, afc, src = m
    out = {'name': name, 'id': mid, 'src': src, 'notes': []}
    n = out['notes']
    if kind == '2fsk':
        k = round(100e3 / inner)
        h = 2 * inner / rate
        n.append('2FSK: K = round(100k/%d) = %d (h = %.2f, no doubling)'
                 % (inner, k, h))
        if h < 0.4:
            k = round(100e3 / (2 * inner))
            n.append('h < 0.4: K doubled to %d' % k)
        if k % 2 == 0:
            db7, inv = 0, (2 if (k // 2) % 2 else 0)
        else:
            db7, inv = 1, (2 if ((k + 1) // 2) % 2 else 0)
        n.append('Table 17: K %s -> DB7 %d, DB8:9 %d' %
                 ('odd' if k % 2 else 'even', db7, inv))
        demod_scheme = 1
        fcut = 0.75 * rate
        bitclk = rate
        outer = inner
    else:
        kraw = 100e3 / (4 * inner)
        k = min(K4FSK, key=lambda v: abs(v - kraw))
        n.append('4FSK: K = Round4FSK(100k/(4x%d) = %.2f) = %d'
                 % (inner, kraw, k))
        db7, inv = k % 2, 0
        n.append('Table 18: K %s -> DB7 %d, DB8:9 0'
                 % ('odd' if k % 2 else 'even', db7))
        demod_scheme = 3
        fcut = 1.6 * rate
        bitclk = rate        # CDR_CLK = 32 x symbol rate for 4FSK
    dem, cdr, demod, disc = clocks(bitclk, k)
    n.append('DEMOD_CLK = XTAL/%d = %.4f MHz, CDR_CLK = /%d = %.1f kHz'
             ' (32 x %d)' % (dem, demod / 1e6, cdr, demod / cdr / 1e3, rate))
    n.append('DISCRIMINATOR_BW = %.4f MHz x %d / 400k = %d'
             % (demod / 1e6, k, disc))
    post = math.ceil(2**11 * math.pi * fcut / demod)
    n.append('POST_DEMOD_BW = ceil(2^11 pi %.0f / DEMOD_CLK) = %d'
             % (fcut, post))
    obw = occupied_bw(kind, rate, outer)
    ifbw = 12500 if obw + 2500 <= 12500 else 18750
    n.append('OBW ~ %.0f Hz (Carson); OBW + 2.5 kHz %s 12.5 kHz -> IF %.2f'
             ' kHz, coarse calibration' % (obw, '<=' if ifbw == 12500
                                           else '>', ifbw / 1e3))
    r4 = (4 | demod_scheme << 4 | db7 << 7 | inv << 8 | disc << 10 |
          post << 20 | IFBW[ifbw] << 30)
    if kind == '4fsk':
        sl = round(78 * outer * k / 100e3)
        n.append('SLICER = round(78 x %d x %d / 100k) = %d' % (outer, k, sl))
    else:
        sl = 0
    r13 = 13 | sl << 4
    scale = round(2**24 * 500 / XTAL)
    if afc:
        rng = 20   # +-5 kHz, doubled for divide-by-2 (Register 10 text)
        r10 = 10 | 1 << 4 | scale << 5 | 11 << 17 | 4 << 21 | rng << 24
        n.append('AFC on: scaling %d, KI 11, KP 4, range %d (+-5 kHz)'
                 % (scale, rng))
    else:
        r10 = 10 | scale << 5 | 11 << 17 | 4 << 21
        n.append('AFC off (offset calibrated by the host)')
    tfd = round(inner / DEV_STEP)
    n.append('TX: TFD = round(%d / %.2f) = %d (%.1f Hz)'
             % (inner, DEV_STEP, tfd, tfd * DEV_STEP))
    out.update(dev=inner, four=1 if kind == '4fsk' else 0)
    out.update(r3=r3(dem, cdr), r4=r4, r10=r10, r13=r13, tfd=tfd,
               txmod=MOD_CODE[txmod], bitrate=rate * (2 if kind == '4fsk'
                                                     else 1))
    return out


# Receive words measured on the stick in place of the formulas: stock
# V01.77's DMR set (flash table 0x8000CB84; RX_INVERT 00 kept, as Table 18).
# 2026-12-11, stock PLL (R1 0x00575041), 5 W at 18 in, live overs:
#   formulas (IF 12.5 kHz, post 8 kHz, K 32, slicer 49): ~ -90 dBm, ~1-6 %
#   this set (IF 25 kHz, post 23.7 kHz, K 36, slicer 51): -66 dBm, 0.6 %
#   stock runtime R4 (post 50 kHz): 3-4 %; old MMDVM_HS set
#   (post 80, slicer 57, manual low gain): 1.7 %
#   slicer 51 -> 55 (datasheet value for K 36): decode window 750 -> 850 Hz,
#   0.35 % steady on a live over; chosen to the spec, not to one radio
#   K 36 -> 32 (Round4FSK: 36 is not an allowed value) with slicer 49, the
#   same threshold in Hz: same 850 Hz window (-675/+175), sweep BER 0.48 %
MEASURED = {
    'DMR': dict(r3=0x364C80D3, r4=(0x81F6E834 & ~(0x3FF << 10)) | 393 << 10,
                r13=13 | round(78 * 1944 * 32 / 100e3) << 4, note=
                'MEASURED: stock V01.77 DMR receive set (rfplan.py MEASURED):'
                ' IF 25 kHz, DEMOD_CLK XTAL/3, post 23.7 kHz; K 32 (Round4FSK,'
                ' stock 36), DISCRIMINATOR_BW 393, slicer 49 (78 x 1944 x 32 / 100k)'),
}


def main():
    plans = [plan(m) for m in MODES]
    for p in plans:
        m = MEASURED.get(p['name'])
        if m:
            p.update(r3=m['r3'], r4=m['r4'], r13=m['r13'])
            p['notes'].append(m['note'])
    print('/* Generated by tools/rfplan.py from the ADF7021 datasheet Rev. D.')
    print(' * Do not edit: change the mode parameters or formulas there.')
    print(' *')
    print(' * Copyright (C) 2026 MW0MWZ')
    print(' * SPDX-License-Identifier: GPL-2.0-only */')
    print('#ifndef RF_PLAN_H\n#define RF_PLAN_H\n\n#include <stdint.h>\n')
    print('struct rf_plan {\n\tuint32_t r3, r4, r10, r13;\n'
          '\tuint16_t bitrate;     /* bit/s on the SPI data clock */\n'
          '\tuint16_t dev_hz;      /* inner (2FSK: full) TX deviation, Hz */\n'
          '\tuint8_t  four;        /* 4FSK: ADF7021 Gray map = NOT(standard) */\n'
          '\tuint8_t  tfd;         /* R2 TX_FREQUENCY_DEVIATION */\n'
          '\tuint8_t  txmod;       /* R2 MODULATION_SCHEME */\n};\n')
    print('#define RF_PLAN_COUNT %d\n' % len(plans))
    for p in plans:
        print('#define RF_PLAN_%s %d' % (p['name'], plans.index(p)))
    print('\nstatic const struct rf_plan rf_plans[RF_PLAN_COUNT] = {')
    for p in plans:
        print('\t/* %s (mode %d): %s' % (p['name'], p['id'], p['src']))
        for line in p['notes']:
            print('\t *   %s' % line)
        print('\t */')
        print('\t{ 0x%08XUL, 0x%08XUL, 0x%08XUL, 0x%08XUL, %d, %d, %d, %d, %d },'
              % (p['r3'], p['r4'], p['r10'], p['r13'], p['bitrate'],
                 p['dev'], p['four'], p['tfd'], p['txmod']))
    print('};\n')
    name, mid, rate, dev, src = POCSAG
    tfd = round(dev / DEV_STEP)
    print('/* POCSAG (mode 6, transmit only): %s' % src)
    print(' *   TX: TFD = round(%d / %.2f) = %d, 2FSK, %d bit/s */'
          % (dev, DEV_STEP, tfd, rate))
    dem, cdr, demod, _ = clocks(rate, 1)
    print('/*   R3: DEMOD_CLK = XTAL/%d, CDR_CLK = /%d = %.1f kHz (32 x %d) */'
          % (dem, cdr, demod / cdr / 1e3, rate))
    print('#define RF_POCSAG_R3 0x%08XUL' % r3(dem, cdr))
    print('#define RF_POCSAG_DEV_HZ %d\n#define RF_POCSAG_TFD %d\n'
          '#define RF_POCSAG_BITRATE %d' % (dev, tfd, rate))
    print('#define RF_DEV_STEP_MHZ %d   /* R2 deviation step, mHz */'
          % round(DEV_STEP * 1000))
    print('\n#endif')


main()
