# Changelog

## 2026-12-24 — Restore ADF7021 receive setup; ADF7021-N calibration

- `firmware/radio.c` `radio_rx()`: restore the complete receive register
  sequence used by DVMEGA-Multimode and MMDVM_HS. After the PLL/clocks
  writes, program `R4` demodulator setup before the IF calibration
  registers, write `R6` fine IF calibration and `R5` coarse calibration,
  then load `R0`, `R2`, `R14`, `R9`, `R10`, `R11`/`R12` sync detector
  setup, `R13` and `R15`. The upstream sequence omitted several of these
  writes, leaving the receiver with a clock and RSSI but no decodable
  frames.
- Detect the ADF7021-N silicon revision (`R7` readback product code
  `0x211`) after chip enable. ADF7021-N parts use the -N fine IF
  calibration tone dividers for the selected `R4` IF filter bandwidth
  (9 kHz: 94/63, 13.5 kHz: 93/63, 18.5 kHz: 94/62), dwell 100, with a
  50 ms calibration wait. Original ADF7021 parts keep the existing
  `0x05070E16` fine-calibration word.
- Verification on a DV4mini (ADF7021-N, silicon readback `0x2111`) at
  439.000 MHz with the FCT R8000A generator (levels at the DV4mini port:
  R8000 generator output less the 20 dB pad; DV4mini commanded to
  439.000264 MHz):
  - P25 C4FM RX: full frame rate from -50 to -95 dBm; partial at -100 dBm
    (11 LDU frames in a 2.5 s window); none at -105 dBm and below.
  - NXDN4800 RX: full frame rate from -50 to -95 dBm; partial at -100 dBm
    (24 frames in 2.5 s); none at -105 dBm and below.
  - Frequency offset (at -70 dBm at the port): P25 full rate from -400 to
    +500 Hz with partial at -500 Hz; NXDN full rate from -200 to +100 Hz,
    none outside that range.
- Bench note: the 441.9 MHz test frequency had an intermittent co-channel
  signal from a separate powered DVMega hotspot tuned to that channel;
  after that hotspot was powered down the 441.9 MHz channel was clean.
