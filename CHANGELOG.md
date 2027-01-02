# Changelog

## Unreleased

### One image for both sticks

- The firmware reads which board it is on, so one image serves 70 cm and
  2 m. The band it found shows in the version string as `VHF` or `UHF`.
- The sticks are not interchangeable: the 2 m board carries an external
  VCO inductor.
- 2 m: 144.000–148.000 MHz, less 145.800–146.000 (satellite).
- 70 cm: transmit from 431.100 MHz, receive from 431.200, to 450.000,
  less 435.000–438.000 (satellite).
- Japan build: 70 cm stops at 440.000 MHz; 2 m stops at 146.000, which
  meets the satellite sub-band, leaving 144.000–145.800.

### ADF7021-N sticks: IF filter and calibration

An ADF7021-N gives 9, 13.5 or 18.5 kHz where the plain part gives 12.5,
18.75 or 25 kHz at the same setting, so every mode was handed a narrower
filter than intended. M17 would not decode; NXDN failed at strong signal
while weak signals kept working.

- Each mode's filter is derived from its own occupied bandwidth, not a
  fixed table.
- The bandwidth is set before the filter is calibrated: the tones are
  chosen per bandwidth, so calibrating at one width and receiving at
  another trims the wrong filter.
- Only the 9 kHz filter — NXDN and dPMR — takes the fine pass. The
  coarse pass leaves up to 2.5 kHz of centre error: over a quarter of a
  9 kHz passband, far less of 13.5 or 18.5 kHz.
- The calibration runs on every receiver power-up. The write that
  carries a stored result is the write that starts a new calibration,
  and the value read back is an absolute tune code, not a correction.
- The receiver is still brought up from reset on a mode change. Leaving
  it running would save settling time only: a bandwidth change calls for
  a calibration either way, and the bandwidth changes on six of the
  seven steps of the mode scan.
- Plain ADF7021 sticks are unchanged.

### Fixes

- An M17 sync must be confirmed by a second one a frame later before the
  mode scan holds. M17's sync patterns are close enough to DMR's to hold
  the scan on DMR traffic. Costs a frame: 80 ms rather than 40 to pick
  up a transmission already running.
- dPMR follows NXDN's tuning offsets when the host sends only six pairs,
  instead of staying uncorrected. A host that sends the seventh pair
  still has the last word.
- An untunable POCSAG frequency disables POCSAG alone, not the whole of
  SET_FREQ. MMDVM-Host sends a fixed 433 MHz whenever POCSAG is off,
  which a 2 m stick cannot tune.
- The POCSAG frequency is checked as a receive channel too: POCSAG only
  transmits, but the receiver is brought up on it to load the mode's
  settings. On 70 cm receive starts 100 kHz above transmit, so
  431.100–431.200 MHz was accepted and then failed to tune. 2 m has no
  such gap.
- A burst that cannot be sent is discarded rather than held. Queued
  bytes count as transmitter activity, so one nothing would ever drain
  kept the modem busy until it was unplugged.

### Smaller release image

- The transport's drop counters, host-loss count, reset cause and AFC
  mean are debug-only and are no longer built into the release image.
  That also drops the 64-bit signed division behind the AFC mean.
- The per-mode tables no longer carry a transmit deviation code that the
  transmitter derives for itself.
- 1.1 KB of flash and 32 bytes of RAM.
- The radio's switch-timing captures are equally unread in a release
  build but stay: the stores sit in the loop that latches R0 within a
  quarter of a bit period.

## v1.6.5 — 2026-12-11

First release. An MMDVM_HS-compatible hotspot modem for the DV4mini,
driven by an unmodified MMDVM-Host.

- D-Star, DMR, System Fusion, P25, NXDN, POCSAG, dPMR and M17.
- Per-mode ADF7021 settings for low BER, with per-mode frequency offsets
  (`ModeOffsets`) to trim each mode on its own.
- MMDVMCal support: BER measurement in every mode, RSSI calibration and
  the interrupt counter.
- RSSI reported to the host in every mode.
- Mode-coloured LED, with MMDVM-Host light control (`Lights`).
- `dv4flash`, a static flashing tool for Linux (ARM and x86) and Windows.
  It leaves the vendor bootloader and the stick's calibration data alone,
  so the factory firmware can always be put back.
