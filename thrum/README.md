# Thrum

A quad multiband compressor for the Percussa SSP.

Thrum splits four channels (FL FR RL RR, the outputs of Spore, Frond and Trip) into two, three or
four frequency bands and compresses each band on its own. It can also lift quiet material
(upward compression), follow an external sidechain on the KEY input, and send each band's gain
reduction out as CV. It is built to be cheap: all four channels run as one NEON register, so one
instance with three bands takes under 1 % of a core at 48 kHz, and several fit in a patch.

---

## About

Thrum is an original design for this repository. Its crossover is Linkwitz-Riley 4th order, built
from state-variable filters, and the bands add back up to an exact allpass: with nothing
compressing, the sound comes out with a flat frequency response, whatever the crossover
frequencies. Detection, the gain curve and attack / release run 3,000 times a second, and every
gain is ramped sample by sample in between. Background reading: the project's research on
Schist, the IEM multiband compressor (Huber 2020), EasyEffects and FabFilter Pro-MB; the filters
follow Andy Simper's (Cytomic) trapezoidal SVF.

---

## Quick start

1. Add Thrum to a slot. Patch your quad (or stereo) signal into **In FL / FR / RL / RR** and
   **Out FL / FR / RL / RR** to your outputs. The SSP only runs modules that are patched; until then
   the screen says *not running*. Unpatched inputs are silence.
2. Three bands are set up at 150 Hz and 1.5 kHz, each at −18 dB threshold, 3:1, 10 ms attack,
   150 ms release. Play something: the bars show how much each band and channel is turned down.
3. Go to a **BAND** page (up / down) and turn **Thresh** and **Ratio**; the curve on the right
   follows the band whose page you are on. **Makeup** (GAIN page) brings the level back up.
4. **Mix** (MAIN) blends in the uncompressed sound for parallel compression.

---

## The screen

- **Band map (left)**: frequency from 20 Hz to 20 kHz, one region per band between the crossover
  lines (their frequencies in orange on the axis). In each region four bars hang from the top: the
  gain reduction of FL, FR, RL and RR, 0 to 24 dB (the scale on the left). The header shows the
  band number and its reduction now (*−4.2*), its lift (*+3.0*), or *BYP* / *MUTE*. The band of the
  curve is shaded; bypassed and muted bands are grey.
- **Curve (right)**: input against output level, −60 to 0 dB, for the selected band: the 1:1 line,
  the threshold, the curve itself (knee, ratio, range, lift, makeup) and a **red dot** where the
  band's level is right now and where it comes out. Next to it the band's settings and its level
  (*in*, or *key* when KEY is patched).
- **Status line**: the page, KEY when patched, the link mode, peak / rms, mix, auto release, and
  *BYPASSED*.
- **CPU** in the title line (see [CPU meter](#cpu-meter)).

The bars and the dot move on every frame the SSP draws (about 17 a second); the rest of the screen
is redrawn when something changes.

---

## Controls

Up / down change the page; the four encoders change the four parameters shown (push while turning
for fine steps).

| page | encoder 1 | encoder 2 | encoder 3 | encoder 4 |
|---|---|---|---|---|
| MAIN | Input (±24 dB) | Output (±24 dB) | Mix (0–100 %) | Link (indep / front-rear / left-right / all) |
| SPLIT | Bands (2 / 3 / 4) | X1 (150 Hz) | X2 (1.5 kHz) | X3 (6 kHz) |
| BAND 1–4 | Thresh (−60 … 0 dB) | Ratio (1 … 20 : 1, then inf) | Attack (0.3 … 200 ms) | Release (10 ms … 2 s) |
| GAIN | Makeup 1 | Makeup 2 | Makeup 3 | Makeup 4 (−12 … +24 dB) |
| LIFT | Lift 1 | Lift 2 | Lift 3 | Lift 4 (off … +18 dB) |
| RANGE | Range 1 | Range 2 | Range 3 | Range 4 (0 … 48 dB) |
| DETECT | Detect (peak / rms) | Knee (0 … 24 dB) | Auto rel (off … 100 %) | Link amt (0 … 100 %) |

Band 1 is the lowest. Pages of bands that are switched off (Bands = 2 or 3) still exist; their
settings wait for when you add the band back.

**Soft buttons**: **Byp 1–4** pass a band through unchanged; **Solo 1–4** play only the soloed
bands (several can be soloed at once). **Left arrow**: **BYPASS** the whole module (the input
passes untouched). **Left shift**: ABOUT / BACK. **Both shifts**: the SSP's system screen (MIDI
learn). Every switch and every gain change glides over about 15 ms, so nothing clicks.

### What the controls do

- **Input / Output**: gain before and after. Input drives the bands harder into their thresholds.
- **Mix**: the dry signal is the bands added back at unity gain, so it lines up with the wet
  signal exactly (no comb filtering at partial mix).
- **Link**: which channels share one gain per band. *indep*: each channel on its own. *front-rear*
  (default): FL with FR, RL with RR, so each stereo pair keeps its image. *left-right*: FL with RL,
  FR with RR. *all*: the whole quad room moves together. **Link amt** blends from each channel's
  own gain (0 %) to the shared one (100 %).
- **Bands / X1–X3**: the number of bands and the crossover frequencies (kept a third of an octave
  apart). Crossovers glide when you turn them.
- **Thresh / Ratio**: above the threshold the level rises only 1/ratio as fast. *inf* is a limiter.
- **Attack / Release**: how fast the band turns down and lets go.
- **Makeup**: gain after compression, per band.
- **Lift**: upward compression. Below the threshold the band's ratio works the other way round:
  quiet material is raised toward the threshold, by at most this much. With Lift on, a band
  compresses from both sides, much like the familiar "OTT" sound. Lift also raises the noise floor
  and the tails of sounds, by up to the Lift amount.
- **Range**: the most a band is turned down. (A global Range parameter from before is still there
  for MIDI and old patches; each band uses the smaller of the two.)
- **Detect**: *peak* reacts to every peak; *rms* to the average level over ~5 ms, smoother.
- **Knee**: how gently the curve bends at the threshold.
- **Auto rel**: program-dependent release. After a short peak the band lets go up to six times
  faster than its Release; after long compression it releases at the set time. Good for drums over
  pads.

---

## Inputs and outputs

| input | |
|---|---|
| In FL, In FR, In RL, In RR | the four channels |
| Thresh | CV added to every band's threshold: ±5 V = ±24 dB |
| Mix | CV added to Mix: +5 V = +100 % |
| Key | external sidechain (below) |

| output | |
|---|---|
| Out FL, Out FR, Out RL, Out RR | the four channels, compressed |
| GR 1 – GR 4 | each band's gain reduction as CV: 0 V = none, +5 V = 24 dB (the most of the four channels). Patch it to duck or open something else, in time with the compressor. |

**KEY**: patch any signal (a kick, a voice, another module's output) into Key. It goes through
Thrum's own crossover, and each band listens to the key's same band instead of to the four
channels: a kick's low end ducks the low band of the quad bus and leaves the mids and highs alone.
All four channels get the same gain, so Link has nothing to do while Key is patched. The status
line says *KEY in*. Key costs about half as much again as Thrum itself, only while it is patched.

---

## MIDI

Set MIDI in on Thrum's MIDI page (TheTechnobear's system menu); Thrum remembers the device by name
and reconnects when USB devices come up in another order. **MIDI learn** (the system screen, CCs)
works on every parameter, the buttons included. The SSP keeps MIDI mappings by parameter position;
new parameters are only ever added at the end.

Thrum reports its state to the grid macros on the Pi (the state link), so a snapshot there saves
and recalls it like the other modules of this repository.

---

## CPU meter

The title line shows this module's own load: *CPU 0.9%* is the average over the last second,
*peak 3%* the slowest single audio block of the last two seconds (orange from 50 %, red from 80 %),
*CPU idle* when no audio arrives. Measured on the SSP for the engine alone (`thrum-bench`, Nov 2026):

| bands | 48 kHz | 96 kHz | with KEY, 48 kHz |
|---|---|---|---|
| 2 | 0.49 % | 0.76 % | 0.65 % |
| 3 | 0.84 % | 1.38 % | 1.25 % |
| 4 | 1.20 % | 2.01 % | 1.88 % |

The plugin adds a little on top (reading CV, the meters); the screen costs time on the SSP's UI
core while it is open, not on the audio.

## When something seems wrong

- **"not running – patch Out FL / FR / RL / RR"**: the SSP does not run unpatched modules.
- **Nothing is compressed**: the level stays under the thresholds (the red dot sits left of the
  threshold line). Lower Thresh or raise Input. A bypassed band shows *BYP*; with a Solo on, the
  other bands show *MUTE*.
- **One side of the room ducks the other**: Link is *front-rear*, *left-right* or *all*. Set it to
  *indep*, or lower Link amt.
- **Quiet passages get noisy**: Lift raises everything below the threshold, noise included. Lower
  Lift or the threshold.
- **The bands don't follow the music but something else**: Key is patched.

**Diagnostics** (from a shell on the SSP):
```
touch /tmp/thrum-debug   # every 2 s: /tmp/thrum-state.txt (rate, block, CPU, patched I/O, GR per band, screen frames)
rm /tmp/thrum-debug      # stop
touch /tmp/thrum-snap    # the next screen frame -> /tmp/thrum-screen.raw (1600 x 480, B G R A)
```

---

## Building

```
core/      the engine (plain C++17, no JUCE): F4.h (four lanes, NEON), Crossover.h (SVF, LR4 split),
           Compressor (bands, detection, curve, ballistics, gains, key)
desktop/   thrum-tests, thrum-render (WAV or a built-in quad loop through Thrum), thrum-bench
ssp/       the SSP plugin (TheTechnobear's framework): processor, main view, compact view, SSPApi
scripts/   test.sh, build-ssp.sh, deploy.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

It uses `../surge` from this repository (Surge's core and the shared StateLink) and a checkout of
[TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) next to the repository
(`../SSP-technobear`); `KETTE_ROOT` and `TB_SSP_ROOT` override both.

```
scripts/test.sh                  # engine tests + build-desktop/render.wav (4 channels)
scripts/build-ssp.sh             # -> build-ssp/thrum.so
scripts/deploy.sh <ssp-host>     # -> /media/BOOT/plugins/thrum.so, then restart the SSP

build-desktop/thrum-render in.wav out.wav thr1=-24 ratio1=4 lift2=6 link=all mix=0.6
build-desktop/thrum-render synth out.wav bands=4 detect=rms autorel=0.8
```

`thrum-render` keys: `bands x1 x2 x3`, per band `thr ratio atk rel mk lift range byp solo` with the
band number (`thr2=-30`), and `in out mix link=ind|fr|lr|all amt detect=peak|rms knee range thr
autorel block seconds`.

On the SSP (cross-built): `cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake`,
then copy `build-arm/thrum-bench` (or `thrum-tests`) to the SSP and run it there.
