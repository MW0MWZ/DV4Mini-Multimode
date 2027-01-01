# Changelog

## Unreleased

### One image for both sticks

The DV4mini shipped as a 70 cm stick and a 2 m stick, and they are not
interchangeable. The synthesiser runs its VCO at twice the channel
frequency, so a 70 cm stick sits at about 878 MHz, inside the ADF7021's
internal 862–950 MHz VCO band, while a 2 m stick would sit near
290 MHz, below every internal band the part has; the 2 m board
therefore carries the external VCO inductor, and each board's filtering
suits its own band besides. The firmware works out which stick it is on
and applies that band's limits.

*Why a single image rather than two.* Separate VHF and UHF builds put
the burden on whoever is flashing, and getting it wrong gives a stick
that appears to work but transmits into a filter that is not for that
band. The stick already records which board it is, so there is nothing
for the firmware to ask and nothing for the user to choose. The band it
settled on appears in the version string as `VHF` or `UHF`, so a wrong
guess would be visible in MMDVM-Host's log on the first run.

*Why these limits.* 2 m covers 144.000–148.000 MHz, with
145.800–146.000 MHz refused because that segment is the satellite
sub-band and a hotspot has no business in it. The Japan image caps 2 m
at 146.000 MHz to match that country's allocation. 70 cm is unchanged.

### ADF7021-N sticks: IF filter selection and calibration

Some DV4mini sticks carry an ADF7021-N in place of the plain ADF7021.
The two parts take the same register settings but do not give the same
IF filter: where the plain part offers 12.5, 18.75 and 25 kHz, the -N
offers 9, 13.5 and 18.5 kHz at the same setting. The per-mode tables
were written for the plain part, so on an -N every mode was handed a
narrower filter than intended and the widest modes lost part of their
own signal. M17 was the worst affected and would not decode at all.

*How the filter is chosen.* Each mode's occupied bandwidth is worked out
from its deviation and symbol rate, the calibration's own ±2.5 kHz
centre tolerance is added, and the mode takes the first filter wide
enough for the total. That follows the datasheet's rule rather than a
fixed table, so it stays correct if a mode's parameters are ever
changed. Plain ADF7021 sticks keep the filter they always had — their
filters were always wide enough, because the tables were written for
them.

*Why the bandwidth is programmed before the filter is calibrated.* The
calibration injects two tones and those tones are chosen per bandwidth.
Calibrating at one width and then receiving at another trims a filter
the receiver is not using. This was not a theoretical concern: it broke
NXDN at strong signal levels, taking it from full frame rate to nothing
at all, while leaving weak signals working — which is what made it hard
to spot. The bandwidth now goes out first and the part is calibrated at
the width it will actually receive on.

*Why only the narrowest filter gets the finer calibration.* The part
offers a coarse pass, which is quick and leaves up to 2.5 kHz of centre
error, and a fine pass, which is slower and lands within half a
kilohertz. The datasheet asks for the fine pass only when the signal
plus that coarse tolerance will not fit the filter, which after the
change above is true of no mode. On the bench the fine pass turned out
to cost as much as it gave: a filter trimmed that tightly holds a
carrier that is off frequency less well. The 9 kHz filter measurably
needs it — without it the frame rate halves at strong signal levels,
because 2.5 kHz is better than a quarter of a 9 kHz passband. NXDN is
the only plan at that width, and dPMR shares the plan, so those two
modes take the fine pass. Every other mode is on 13.5 or 18.5 kHz,
where the same error is a much smaller share, and is left on the
coarse pass. M17 gains the most: it now frames 500 Hz off channel, where
before it produced nothing, and its exact-match rate 250 Hz off channel
rose from single figures to better than 20 in 38.

*What the 9 kHz filter actually wants.* Driving the filter's manual
trim by hand, one count at a time, puts a number on the paragraph
above. On the unit measured, NXDN held its full frame rate only between
+4 and +18 counts of IF_FILTER_ADJUST when warm, and between +2 and +19
from cold; at +20 it was partial and at +1 it produced nothing. The
coarse pass on its own leaves that trim at zero, which falls just
outside the window at either temperature — so the centre of the
passband sits at the edge of where the mode will decode. That is the
whole of the difference between a full frame rate and half of one, and
it is why this filter, and only this filter, is worth the extra
milliseconds. It also says the coarse result is not centred. Reading
the filter's tune code straight after each pass puts the coarse
position six to eight counts below the fine one, depending on the unit
and steady across temperature on any one of them. A different part
lands somewhere else again, which is why the trim has to be measured on
the part rather than assumed.

*How long a calibration takes, and how long the firmware waits.* The
datasheet gives 200 µs for the coarse pass and 8.2 ms typical for the
fine one. Timed against the part's own calibration-complete signal, the
fine pass finished in 10 ms on every unit tried. Nothing may access the
part while a calibration is running, and the millisecond timer only
guarantees one tick fewer than it is asked for, so the waits are 12 ms
for the fine pass and 2 ms for the coarse one, each leaving a clear
millisecond in hand. The coarse wait was previously a single tick,
which guaranteed nothing and could let the next register write land
inside the 200 µs. That last part is the one change in this section
that reaches a plain ADF7021 as well: those sticks only ever take the
coarse pass, so they were the ones most often exposed to it.

*Why the calibration runs on every receiver power-up.* The datasheet
describes calibrating once and writing the stored result back through
IF_FILTER_ADJUST on later power-ups, and that was tried. It does not
work as written here: the register write that carries the stored result
is the same write that sets IF_CAL_COARSE, and that bit is what starts
a calibration, so the coarse pass ran and re-centred the filter over
the value just supplied. The symptom was NXDN decoding on the first
configuration after boot and then falling to nothing at strong signal
levels on every later one. The field is also too small to hold what the
readback produces — IF_FILTER_ADJUST is a sign and five magnitude bits,
±31, while the value the datasheet derives from the readback spans
±128. The premise behind that subtraction does not hold either. The
byte is an absolute tune code for the filter, not a correction centred
on 128: it moves one count for every count written to
IF_FILTER_ADJUST, it differs from part to part, and it drifts with
temperature. Subtracting 128 gave −3 on a unit whose filter wanted a
positive trim throughout. Since only the 9 kHz filter is
fine-calibrated now, caching saved about 10 ms on two modes of the
seven, against a 200 ms scan dwell, so the calibration simply runs
every time. That removes the failure, the clamped value and a
staleness timer together, and the mode scan is unaffected.

*Why a stored result is the wrong answer even when it works.* A
correction can be derived that does hold across parts and
temperatures, by reading the filter's tune code after the fine pass
and again after a coarse one and storing the difference. It was tried
and it measures correctly. It is still not used, for a reason that has
nothing to do with whether the arithmetic is right: the calibration is
only lost because the receiver is brought up from reset on every mode
change, and a stored correction is an elaborate way of rebuilding
something that was discarded a millisecond earlier for no reason.
Leaving the part running would make the question disappear rather than
answer it, and would save the whole of the time rather than most of
it. Of the three ways to have a correctly tuned filter — calibrate it,
reconstruct it, or not throw it away — reconstructing it is the only
one that can be silently wrong, and the only one that needs stored
state to go wrong in.

*How this was established.* Every claim above was measured on
ADF7021-N sticks with a signal generator and a reference modulation
source, across NXDN, P25, D-Star, System Fusion, DMR and M17, at two
signal levels, over ±500 Hz of carrier offset, and with the receiver
reconfigured mid-run to catch the faults that only appear after the
first set-up. The filter figures were taken from two units, warm and
from cold, because a single part cannot show which of them are
properties of the design and which are properties of that one part.
Nothing here rests on the datasheet alone. Three findings contradict
it outright and were only caught on the bench: the documented way of
storing and re-applying a calibration cannot work, because the write
that carries the result is the write that starts a new calibration;
the readback the documented formula subtracts 128 from is an absolute
tune code rather than a correction, so the subtraction has no meaning;
and the eight upper bits of that readback are not the zeros the
readback-format figure shows. A fourth is a matter of degree: the fine
pass is given as 8.2 ms typical and takes 10 ms on every part tried.
The frequencies, register settings and remaining timings come from the
ADF7021 Rev. D and ADF7021-N Rev. B datasheets.

### M17 sync confirmation

An M17 sync match now has to be confirmed by a second one a frame later
before the mode scan is held.

*Why.* M17's frame sync patterns are close enough to DMR's that a
single match can fire on DMR traffic. The scan then stops on M17 and
sits there while the DMR transmission it was actually hearing goes by.
Requiring a second sync one frame later removes the false hold
entirely. It costs one frame, so an M17 transmission already in
progress takes up to 80 ms rather than 40 ms to be picked up, which is
well inside the scan's dwell on that mode.

### dPMR follows NXDN's tuning offsets

A host that sends only six pairs of mode offsets now leaves dPMR
following NXDN instead of leaving it uncorrected.

*Why.* The per-mode offsets answer for the stick's own frequency error,
not for something about each mode, and dPMR runs on NXDN's plan — the
same demodulator, deviation, filter and slicer. There is nothing for
the two to disagree about. But the offsets arrive as six pairs from a
stock host, covering D-Star through M17, and the seventh pair for dPMR
is optional; a SET_FREQ clears them all, so dPMR was left on zero while
every other mode carried the correction the operator had measured. On a
stick wanting a few hundred hertz that put dPMR alone off channel by
the whole of it. A host that does send the seventh pair still has the
last word, so an operator who wants them to differ can still say so.

### POCSAG

A POCSAG frequency the stick cannot tune now disables POCSAG alone.

*Why.* It used to take the whole modem down, so one out-of-range POCSAG
frequency in a configuration cost the operator every voice mode as
well. That is not a contrived case: MMDVM-Host sends a fixed 433 MHz
as the POCSAG frequency whenever POCSAG is switched off, which a 2 m
stick cannot tune, and refusing the whole of SET_FREQ over it stopped
the host from starting at all. POCSAG alone is now switched off and
the voice modes are unaffected.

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
