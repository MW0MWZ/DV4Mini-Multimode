#!/usr/bin/env python3
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
"""Simulated DV4mini on a pseudo-terminal, for testing dv4flash off-hardware.

usage: sim_stick.py LINK IMAGE PHASES RESULT
  LINK    path of a symlink to the current pty (stands in for /dev/ttyACM0)
  IMAGE   the image dv4flash is expected to write
  PHASES  comma list run in order, each on a fresh pty (a USB reset):
          stock  answers 5/17/18 like V01.77; command 11 ends the phase
          stockidle  same, but ends after 4 s without traffic
          bootq  bootloader that sends nothing until the handshake
          boot   vendor bootloader: handshake, page requests, checks pages
  RESULT  file that gets PASS or FAIL lines

Everything here follows the protocol notes in DV4Mini/DV4mini-MMDVM-design.md;
it checks dv4flash against that reading of the protocol, not the real stick.
"""
import os, pty, select, sys, termios, time, tty

HDR = bytes([0x71, 0xFE, 0x39, 0x1D])
BASE, PAGE = 0x80004000, 512

def crc_x25(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc ^ 0xFFFF

assert crc_x25(b"123456789") == 0x906E

def frame_out(cmd, payload=b""):
    n = len(payload)
    f = HDR + bytes([cmd | (0x80 if n & 0x100 else 0), n & 0xFF]) + payload
    if n:
        x = 0
        for b in f:
            x ^= b
        f += bytes([x])
    return f

class Phase:
    def __init__(self, link):
        self.m, s = pty.openpty()
        tty.setraw(s)
        self.s = s
        tmp = link + ".tmp"
        if os.path.lexists(tmp):
            os.unlink(tmp)
        os.symlink(os.ttyname(s), tmp)
        os.replace(tmp, link)
        self.buf = b""

    def send(self, cmd, payload=b""):
        os.write(self.m, frame_out(cmd, payload))

    def frames(self, timeout):
        """Yield host frames (no check byte) arriving within timeout."""
        r, _, _ = select.select([self.m], [], [], timeout)
        if r:
            try:
                self.buf += os.read(self.m, 4096)
            except OSError:
                return
        while True:
            i = self.buf.find(HDR)
            if i < 0:
                self.buf = self.buf[-3:]
                return
            self.buf = self.buf[i:]
            if len(self.buf) < 6:
                return
            n = self.buf[5] | (0x100 if self.buf[4] & 0x80 else 0)
            if len(self.buf) < 6 + n:
                return
            cmd, pl = self.buf[4] & 0x7F, self.buf[6:6 + n]
            self.buf = self.buf[6 + n:]
            yield cmd, pl

    def close(self):
        os.close(self.m)
        os.close(self.s)

def run_stock(ph, log, expect11=True):
    end = time.time() + 30
    last = time.time()
    ph.send(10, b"set 70m band")    # the stock app says this when it starts
    while time.time() < end:
        if not expect11 and time.time() - last > 4:
            log("stock: idle, phase over")
            return True
        for cmd, pl in ph.frames(0.1):
            last = time.time()
            if cmd == 18:
                ph.send(18, b"V01.77")
            elif cmd == 5:
                ph.send(5, bytes([0xFF, 0x8A]) + b"\x00" * 6 + b"w" + bytes(range(31)))
            elif cmd == 17:
                ph.send(17, bytes([0x00, 0x04, 0xA3, 0x12, 0x34, 0x56]) + pl + b"\xAA\x55")
            elif cmd == 11:
                log("stock: got command 11, resetting")
                return True
    log("FAIL stock: no command 11 within 30 s")
    return False

def run_boot(ph, image, log, quiet=False):
    ok = True
    flash = {}
    # Handshake: command 5 then 17 with 4 bytes.
    got5 = got17 = False
    end = time.time() + 10
    if not quiet:
        ph.send(10, b"DV4mini bootloader (sim)")
    while not (got5 and got17) and time.time() < end:
        for cmd, pl in ph.frames(0.1):
            if cmd == 5:
                got5 = True
                ph.send(5, b"\x00" * 40)
            elif cmd == 17:
                if len(pl) != 4:
                    log("FAIL boot: command 17 payload %d bytes" % len(pl)); ok = False
                got17 = True
    if not (got5 and got17):
        log("FAIL boot: handshake incomplete (5=%s 17=%s)" % (got5, got17))
        return False

    # Ask once for the bootloader's own area: it must be ignored.
    ph.send(12, (0x80000000).to_bytes(4, "little"))
    # A corrupted frame (bad XOR) must be dropped.
    bad = bytearray(frame_out(12, (BASE + 0x200).to_bytes(4, "little")))
    bad[-1] ^= 0x5A
    os.write(ph.m, bytes(bad))

    addr, part, last_ask, asked_dup = BASE, {}, 0, False
    end = time.time() + 120
    while time.time() < end:
        if time.time() - last_ask > 0.7:
            ph.send(12, addr.to_bytes(4, "little"))
            last_ask = time.time()
        for cmd, pl in ph.frames(0.05):
            if cmd == 5:
                ph.send(5, b"\x00" * 40)
                continue
            if cmd == 17:
                continue
            if cmd not in (13, 14, 15, 16):
                log("FAIL boot: unexpected command %d" % cmd); ok = False
                continue
            part[cmd] = pl
            if cmd not in (15, 16):
                continue
            a, b = part.get(13, b""), part.get(14, b"")
            part = {}
            if len(a) != 200 or len(b) != 200 or len(pl) != 122:
                log("FAIL boot: page split %d/%d/%d" % (len(a), len(b), len(pl))); ok = False
                continue
            pg = a + b + pl
            pa = int.from_bytes(pg[0:4], "big")
            ln = int.from_bytes(pg[4:8], "big")
            crc = pg[520] | pg[521] << 8
            if pa < BASE:
                log("FAIL boot: host sent data for 0x%08X" % pa); ok = False
                continue
            if crc != crc_x25(pg[:520]):
                log("FAIL boot: CRC 0x%04X at 0x%08X" % (crc, pa)); ok = False
                continue
            if pa != addr:
                log("note boot: page 0x%08X while waiting for 0x%08X" % (pa, addr))
                continue
            if ln != len(image):
                log("FAIL boot: length field %d, image %d" % (ln, len(image))); ok = False
            flash[pa] = pg[8:520]
            is_last = pa - BASE + PAGE >= ln
            if (cmd == 16) != is_last:
                log("FAIL boot: page 0x%08X ended with %d" % (pa, cmd)); ok = False
            if cmd == 16:
                data = b"".join(flash[BASE + i * PAGE] for i in range(len(flash)))
                if data[:len(image)] != image:
                    log("FAIL boot: flash contents differ"); ok = False
                elif any(x != 0x00 for x in data[len(image):]):
                    log("FAIL boot: padding is not 0x00 (vendor pads with zeros)"); ok = False
                else:
                    log("boot: %d pages written, contents match" % len(flash))
                # Like the real stick: go on asking for the next page (about
                # once a second) until the host polls with command 7, then
                # restart into the app. Nothing may answer the requests.
                nxt = (pa + PAGE).to_bytes(4, "little")
                t_end = time.time() + 30
                while time.time() < t_end:
                    ph.send(12, nxt)
                    for c, _ in ph.frames(1.0):
                        if c in (13, 14, 15, 16):
                            log("FAIL boot: host answered a request past the end"); ok = False
                        if c == 7:
                            log("boot: polled with command 7, starting the app")
                            return ok
                log("FAIL boot: never polled with command 7 after the last page")
                return False
            addr += PAGE
            # Ask for the second page twice, as a slow bootloader would.
            if addr == BASE + 2 * PAGE and not asked_dup:
                asked_dup = True
                ph.send(12, (BASE + PAGE).to_bytes(4, "little"))
            ph.send(12, addr.to_bytes(4, "little"))
            last_ask = time.time()
    log("FAIL boot: timed out")
    return False

def main():
    link, image_path, phases, result = sys.argv[1:5]
    image = open(image_path, "rb").read()
    out = open(result, "w")
    def log(s):
        out.write(s + "\n"); out.flush()
    allok = True
    for p in phases.split(","):
        ph = Phase(link)
        if p == "stock":
            ok = run_stock(ph, log)
        elif p == "stockidle":
            ok = run_stock(ph, log, expect11=False)
        else:
            ok = run_boot(ph, image, log, quiet=(p == "bootq"))
        allok &= ok
        log("phase %s: %s" % (p, "ok" if ok else "FAILED"))
        if not ok:
            break
        time.sleep(0.3)
        ph.close()
    log("PASS" if allok else "FAIL")

if __name__ == "__main__":
    main()
