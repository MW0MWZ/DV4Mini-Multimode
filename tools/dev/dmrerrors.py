#!/usr/bin/env python3
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
"""Where DMR receive bit errors fall, from `mmdvmprobe -m 2 -r` output.

For each DMR voice burst (DMR_DATA1/2 frames, flags 0x20 voice sync or
0x00-0x05 voice), the three AMBE frames' A (Golay 24,12) and B (Golay
23,12, PRNG-whitened) words are corrected as MMDVMCal's BERCal does, and
each corrected bit is mapped back to its position in the 264-bit burst.
Voice-sync bursts also compare the 48 sync bits with the MS and BS voice
sync patterns.

Reported:
  * BER over the A+B bits (the figure MMDVMCal prints);
  * errors by position in the burst (eighths of 264 bits);
  * errors by bit within the dibit: DMR maps dibits 01 +3, 00 +1, 10 -1,
    11 -3 (Gray), so the first bit is the sign (a +1/-1 decision across
    zero) and the second the magnitude (a 1/3 decision at the slicer
    threshold);
  * errors by burst within each over.

Tables are read from MMDVMCal's sources (BERCal.cpp, Golay24128.cpp).

Usage: dmrerrors.py MMDVMCal_SRC_DIR capture.txt
SPDX-License-Identifier: GPL-2.0-only
"""
import re
import sys


def c_table(src, name):
    m = re.search(name + r"\[\]\s*=\s*\{(.*?)\};", src, re.S)
    return [int(v.rstrip("Uu"), 0) for v in re.findall(r"0x[0-9A-Fa-f]+U?|\d+U?", m.group(1))]


def main():
    d, cap = sys.argv[1], sys.argv[2]
    ber = open(d + "/BERCal.cpp").read()
    gol = open(d + "/Golay24128.cpp").read()
    A = c_table(ber, "DMR_A_TABLE")
    B = c_table(ber, "DMR_B_TABLE")
    PRNG = c_table(ber, "PRNG_TABLE")
    E23 = c_table(gol, "ENCODING_TABLE_23127")
    E24 = c_table(gol, "ENCODING_TABLE_24128")

    def dec23(code):
        best, bd = 0, 99
        for data, cw in enumerate(E23):    # table: 23-bit codeword << 1
            w = bin(code ^ (cw >> 1)).count("1")
            if w < bd:
                best, bd = data, w
                if w == 0:
                    break
        return best

    def pos(base, frame):
        p = base + 72 * frame
        if frame == 1 and p >= 108:
            p += 48
        return p if frame < 2 else base + 192

    def bit(buf, p):
        return (buf[p >> 3] >> (7 - (p & 7))) & 1

    sync = {"MS": 0x7F7D5DD57DFD, "BS": 0x755FD7DF75F7}
    errs_pos = [0] * 264
    bits_pos = [0] * 264
    tot_e = tot_b = 0
    sync_e = sync_b = 0
    overs, cur = [], None
    last_t = -9.0
    for line in open(cap):
        m = re.match(r"\s*([\d.]+) < (DMR_DATA[12]|DMR_LOST[12])\s*(.*)", line)
        if not m:
            continue
        t = float(m.group(1))
        if m.group(2).startswith("DMR_LOST"):
            continue
        hx = m.group(3).split()
        if len(hx) < 34:
            continue
        flags = int(hx[0], 16)
        buf = bytes(int(h, 16) for h in hx[1:34])
        if flags & 0x40:            # data sync: header / terminator
            continue
        if t - last_t > 1.0 or cur is None:
            cur = []
            overs.append(cur)
        last_t = t
        be = bb = 0
        for f in range(3):
            a = b = 0
            ap = [pos(A[i], f) for i in range(24)]
            bp = [pos(B[i], f) for i in range(23)]
            for i, p in enumerate(ap):
                a |= bit(buf, p) << (23 - i)
            for i, p in enumerate(bp):
                b |= bit(buf, p) << (22 - i)
            data = dec23(a >> 1)
            ea = E24[data] ^ a
            pr = PRNG[data] >> 1
            datb = dec23(b ^ pr)
            eb = ((E23[datb] >> 1) ^ pr) ^ b
            for i, p in enumerate(ap):
                bits_pos[p] += 1
                if (ea >> (23 - i)) & 1:
                    errs_pos[p] += 1
                    be += 1
            for i, p in enumerate(bp):
                bits_pos[p] += 1
                if (eb >> (22 - i)) & 1:
                    errs_pos[p] += 1
                    be += 1
            bb += 47
        tot_e += be
        tot_b += bb
        cur.append((t, flags, be))
        if flags & 0x20:
            s = 0
            for p in range(108, 156):
                s = (s << 1) | bit(buf, p)
            k = min(sync, key=lambda n: bin(s ^ sync[n]).count("1"))
            sync_e += bin(s ^ sync[k]).count("1")
            sync_b += 48
    if not tot_b:
        print("no DMR voice bursts in", cap)
        return
    print("voice bursts %d, overs %d" % (sum(len(o) for o in overs), len(overs)))
    print("A+B BER %.3f%% (%d/%d)" % (100.0 * tot_e / tot_b, tot_e, tot_b))
    if sync_b:
        print("sync BER %.3f%% (%d/%d)" % (100.0 * sync_e / sync_b, sync_e, sync_b))
    sign = sum(errs_pos[p] for p in range(0, 264, 2))
    mag = sum(errs_pos[p] for p in range(1, 264, 2))
    sb = sum(bits_pos[p] for p in range(0, 264, 2))
    mb = sum(bits_pos[p] for p in range(1, 264, 2))
    print("sign bit (+1/-1) errors %d/%d %.3f%%;  magnitude bit (1/3) errors %d/%d %.3f%%"
          % (sign, sb, 100.0 * sign / max(sb, 1), mag, mb, 100.0 * mag / max(mb, 1)))
    print("by position in the burst (bits, errors/bits):")
    for k in range(8):
        r = range(k * 33, k * 33 + 33)
        e = sum(errs_pos[p] for p in r)
        n = sum(bits_pos[p] for p in r)
        print("  %3d-%3d  %4d/%-5d %6.3f%%" % (r[0], r[-1], e, n, 100.0 * e / max(n, 1)))
    for i, o in enumerate(overs):
        e = [x[2] for x in o]
        print("over %d: %.1fs, %d bursts, errors first 5 bursts %s, rest mean %.2f/burst"
              % (i + 1, o[-1][0] - o[0][0], len(o), e[:5],
                 sum(e[5:]) / max(len(e) - 5, 1)))


if __name__ == "__main__":
    main()
