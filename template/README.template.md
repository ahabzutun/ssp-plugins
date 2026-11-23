# Tmpl

TMPL_DESCRIPTION

## Quick start

1. Add Tmpl to a slot and **patch Mix L and Mix R**. The SSP only runs modules that are patched;
   until then the screen says *not running*.
2. With nothing in Clock it runs on MIDI clock if one is coming in, else on its internal clock.
3. **PLAY** (soft button 1) plays a ping; the pattern plays on the clock.

## Controls

Up / down change the page; the four encoders change the four parameters shown (push while turning
for fine steps).

| page | encoder 1 | encoder 2 | encoder 3 | encoder 4 |
|---|---|---|---|---|
| SOUND | Decay s | Pitch | Output | Velocity |
| PATTERN | Chance | Seed | | |
| CLOCK | Clock | Int BPM | | |

Buttons: **PLAY**. Left arrow: **STOP**. Right shift: **ABOUT** / **BACK**. Both shifts: MIDI learn.

## Inputs and outputs

| input | |
|---|---|
| Clock | 16th-note clock (trigger) |
| Reset | pattern back to step 1 |
| Trig | plays a ping; the voltage sets velocity |
| Pitch | 1 V/oct, added to Pitch |
| Chance | CV added to Chance (+5 V = +1) |

| output | |
|---|---|
| Mix L, Mix R | audio |
| Hit | 5 ms trigger for every ping |

## MIDI

Set MIDI in, channel and *note input* on Tmpl's MIDI page (TheTechnobear's system menu). Notes play
a ping (C4 = as set, velocity = loudness). MIDI clock (24 ppqn) steps the pattern on 16ths; MIDI
Start resets it. The MIDI input is remembered by name and reconnected when USB devices come up in
another order.

## Diagnostics

From a shell on the SSP: `touch /tmp/tmpl-debug` writes `/tmp/tmpl-state.txt` every 2 s
(clock, patched inputs and outputs, MIDI); `rm /tmp/tmpl-debug` stops it.

## Building

```
core/      engine (plain C++17, no JUCE)
desktop/   tmpl-tests, tmpl-render
ssp/       the SSP plugin (TheTechnobear's framework)
scripts/   test.sh, build-ssp.sh, deploy.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

```
scripts/test.sh                  # engine tests + build-desktop/render.wav
scripts/build-ssp.sh             # -> build-ssp/tmpl.so
scripts/deploy.sh <ssp-host>     # -> /media/BOOT/plugins/tmpl.so, then restart the SSP
```
