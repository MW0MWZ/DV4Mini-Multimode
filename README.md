<h1 align="center">DV4Mini-Multimode</h1>

<p align="center">
  <strong>Open multimode firmware for the DV4mini USB stick</strong><br>
  D-Star · DMR · YSF · P25 · NXDN · POCSAG · dPMR · M17
</p>

<p align="center">
  <img alt="The DV4mini USB stick" src="http://xreflector.net/Download/DV4mini/DV4mini.jpg" width="420"><br>
  <sub>DV4mini photo: <a href="http://xreflector.net/">xreflector.net</a></sub>
</p>

<p align="center">
  <a href="https://github.com/MW0MWZ/DV4Mini-Multimode/actions/workflows/build.yml"><img alt="Build" src="https://github.com/MW0MWZ/DV4Mini-Multimode/actions/workflows/build.yml/badge.svg"></a>
  <a href="https://github.com/MW0MWZ/DV4Mini-Multimode/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/MW0MWZ/DV4Mini-Multimode?sort=semver&label=release"></a>
  <a href="https://github.com/MW0MWZ/DV4Mini-Multimode/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/MW0MWZ/DV4Mini-Multimode/total"></a>
  <a href="LICENSE"><img alt="Licence: GPL-2.0" src="https://img.shields.io/badge/licence-GPL--2.0-blue"></a>
  <img alt="Flasher: Linux and Windows" src="https://img.shields.io/badge/flasher-Linux%20%7C%20Windows-informational">
</p>

DV4Mini-Multimode turns the DV4mini into an MMDVM_HS-compatible hotspot
modem that MMDVM-Host drives like any other. One image covers both the
70 cm and the 2 m stick: the firmware reads which one it is on and sets
its band to match.

| | |
|---|---|
| **Modes** | D-Star · DMR · YSF · P25 · NXDN · POCSAG · dPMR · M17 (experimental) |
| **Operation** | Simplex hotspot, 70 cm or 2 m |
| **Host** | MMDVM-Host, as an MMDVM_HS modem on `/dev/ttyACM0` |
| **Hardware** | AT32UC3B064 + ADF7021 / ADF7021-N, 14.7456 MHz TCXO |

## Features

- **MMDVM_HS protocol.** Works with an unmodified MMDVM-Host, MMDVMCal and
  dashboards that expect an MMDVM_HS hotspot.
- **Low BER in every mode.** Per-mode ADF7021 settings, taken from the
  datasheet and tuned on air.
- **ADF7021-N aware.** Detects the ADF7021-N silicon revision and uses its
  IF filter calibration tones for the selected receive bandwidth; original
  ADF7021 parts keep the default calibration.
- **Per-mode frequency offsets** (`ModeOffsets`) to trim each mode on its own.
- **MMDVMCal support.** BER measurement in every mode, RSSI calibration and
  the interrupt counter.
- **RSSI** reported to the host in every mode.
- **Mode-coloured LED** with MMDVM-Host light control (`Lights`).
- **One image for both sticks.** The DV4mini came as a 70 cm and a 2 m
  variant. The firmware reads which one it is at start-up and sets its band
  accordingly, so there is nothing to choose when you flash.
- **Safe flashing.** The vendor bootloader and the stick's own calibration
  data are never touched, so you can always go back to stock.

## Bands and frequencies

The DV4mini shipped as a 70 cm stick and a 2 m stick. They are not
interchangeable: the 2 m board carries the external VCO inductor the
ADF7021 needs below its internal 862–956 MHz VCO band, and each board's
filtering suits its own band. **The firmware works out which stick it is
on at start-up** and applies that band's limits, so there is one image for
both. The band it settled on appears in the version string as `VHF` or
`UHF`.

**70 cm stick**

| | |
|---|---|
| Receive | 431.200 – 450.000 MHz |
| Transmit | 431.100 – 450.000 MHz |
| Refused | 435.000 – 438.000 MHz (satellite sub-band) |

**2 m stick**

| | |
|---|---|
| Receive | 144.000 – 148.000 MHz |
| Transmit | 144.000 – 148.000 MHz |
| Refused | 145.800 – 146.000 MHz (satellite sub-band) |

**Japan (`-japan` firmware)**

Japan allocates 430–440 MHz and 144–146 MHz, so that image caps both
bands lower. It picks its stick's band the same way; only the top end
differs.

| | 70 cm stick | 2 m stick |
|---|---|---|
| Receive | 431.200 – 440.000 MHz | 144.000 – 146.000 MHz |
| Transmit | 431.100 – 440.000 MHz | 144.000 – 146.000 MHz |
| Refused | 435.000 – 438.000 MHz | 145.800 – 146.000 MHz |

On 2 m the satellite sub-band takes the top of Japan's allocation, so what
is left to use there is 144.000 – 145.800 MHz.

Frequencies outside these ranges, including those reached through mode
offsets, are refused by the modem (NAK).

**Why 431.2 MHz and not 430 or 420?** The ADF7021's specified tuning range
on this board starts at 431 MHz. Below that, the stick's synthesiser
wouldn't reliably lock in testing, possibly because of the board's design.
Rather than risk an unlocked receiver or transmitter, the modem refuses
the frequencies known to be troublesome. Receive sits 100 kHz higher than
transmit because the receiver tunes 100 kHz below the channel. On 2 m the
VCO has room to spare, so receive and transmit both start at 144.000 MHz.

The top ends are 450 MHz, the highest 70 cm frequency any country
allocates to amateurs, and 148 MHz for 2 m, the top of the band in
ITU Regions 2 and 3.

### How the stick is identified

A byte of factory data that the vendor bootloader holds at `0x800007F0`
marks the band: bit 7 set is believed to mark a 2 m board. Reading it
wrong cannot harm the stick — the synthesiser simply will not lock on the
other band's frequencies.

Flashing cannot disturb it. The byte is in flash page 3, inside the vendor
bootloader's own `0x80000000`–`0x80003FFF`, which the bootloader executes
from and therefore cannot erase. This firmware writes one flash page ever
— page 127, to ask for the bootloader — and `dv4flash` declines to feed
the bootloader any page below `0x80004000`. So the band survives flashing,
reflashing and going back to stock.

## LED

| Mode | Colour |
|---|---|
| D-Star | cyan |
| DMR | light green |
| YSF | yellow |
| P25 | purple |
| NXDN | blue |
| POCSAG | pink |
| dPMR | orange |
| M17 | white |

| State | Pattern |
|---|---|
| Standby | red, 3 flashes a second |
| Listening in a mode | mode colour, 3 flashes a second |
| Receiving | mode colour, 10 flashes a second |
| Transmitting | mode colour, solid |

## Download

Each [release](../../releases) has the firmware and `dv4flash` ready to run:

| File | For |
|---|---|
| `dv4mini-multimode-<version>.fw2` | the stick, either band — it picks 70 cm or 2 m itself |
| `dv4mini-multimode-<version>-japan.fw2` | the same, for Japan's band plan (up to 440 and 146 MHz) |
| `dv4flash-linux-armhf` | Raspberry Pi with a 32-bit OS, including Pi-Star |
| `dv4flash-linux-aarch64` | 64-bit ARM Linux |
| `dv4flash-linux-x86_64` | PC Linux |
| `dv4flash-windows-x86_64.exe` | Windows |

The Linux binaries are fully static and run on any distribution, Alpine
included. `SHA256SUMS` lists the checksums.

## Flashing

Flashing uses `dv4flash`, run on the machine the stick is plugged into.
Stop MMDVM-Host first, or anything else holding the port. dv4flash finds
the stick by itself. Use `-d` to name the port if you need to.

```sh
dv4flash identify                       # what is on the stick now
dv4flash flash dv4mini-multimode.fw2    # install this firmware
dv4flash flash DV4mini_177.fw2          # back to the stock firmware
```

If a flash is interrupted, the stick waits in its bootloader. Run `flash`
again.

The stock firmware, `DV4mini_177.fw2` (V01.77), can be downloaded from
[xreflector.net](http://xreflector.net/Download/DV4mini/Firmware/inhalt.html).
Unzip it and flash it as above to go back to stock. An unmodified copy is
also kept in [`stock-firmware/`](stock-firmware/). It is hosted here only
for archive purposes, and to help recover a stick to its factory firmware
should that ever be needed.

## Host set-up

In `MMDVM-Host.ini`, set the modem up as a USB MMDVM_HS hotspot:

```ini
[Modem]
Protocol=uart
UARTPort=/dev/ttyACM0
UARTSpeed=115200
```

The stick reports itself as
`MMDVM_HS-v1.6.5 <date> 14.7456MHz ADF7021 DV4mini FW by MW0MWZ ... UHF
GitID #<commit>`, with `VHF` in place of `UHF` on a 2 m stick.

dPMR needs an MMDVM-Host with dPMR support.

## Building

See [`tools/README.md`](tools/README.md) for building the toolchain, the
firmware and `dv4flash`. The short version:

```sh
tools/toolchain/build-toolchain.sh /opt/avr32   # once
AVR32_PREFIX=/opt/avr32 firmware/build.sh       # -> firmware/build/dv4mini-multimode.fw2
tools/build.sh                                  # -> tools/build/dv4flash-linux-<arch>
```

## Credits

The DV4mini port, the radio and USB drivers, `dv4flash` and the build
tooling are by **MW0MWZ**.

The modem's protocol layer is built on the work of others:

- **[MMDVM_HS](https://github.com/juribeparada/MMDVM_HS)** by Jonathan
  Naylor G4KLX and Andy Uribe CA6JAU. It provides the D-Star, DMR, YSF, P25,
  NXDN, M17 and POCSAG protocol code and the host protocol, which itself
  builds on [MMDVM](https://github.com/g4klx/MMDVM) by Jonathan Naylor G4KLX.
- **[DVMEGA-Multimode](https://github.com/mjwgeek/DVMEGA-Multimode)** by
  Mike WG5EEK. Its port of that protocol layer to a small microcontroller
  is the base this firmware's modem layer started from.

The DV4mini photo and the stock firmware are from
[xreflector.net](http://xreflector.net/).

With thanks to Colin Durbridge G4EML, Florian Wolters DF2ET and KI6ZUM,
whose code is also part of the protocol layer. Each source file names its
copyright holders.

## Licence

GPL-2.0. See [`LICENSE`](LICENSE).
