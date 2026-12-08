# Veya

spectral warp and retune for drums

## Quick start

1. Add Veya to a slot and **patch Mix L and Mix R**. The SSP only runs modules that are patched;
   until then the screen says *not running*.
2. With nothing in Clock it runs on MIDI clock if one is coming in, else on its internal clock.
3. **PLAY** (soft button 1) plays a ping; the pattern plays on the clock.
4. **SOUNDS** (right shift) to choose a sound for the pings, or make one from WAVs on the card.

## Controls

Up / down change the page; the four encoders change the four parameters shown (push while turning
for fine steps).

| page | encoder 1 | encoder 2 | encoder 3 | encoder 4 |
|---|---|---|---|---|
| SOUND | Decay s | Pitch | Output | Velocity |
| PATTERN | Chance | Seed | | |
| CLOCK | Clock | Int BPM | | |

Buttons: **PLAY**. Left arrow: **STOP**. Right shift: **SOUNDS**. Left shift: **ABOUT**. Both
shifts: MIDI learn. The CPU meter in the title line is Veya's own audio time (average, and peak over
2 s).

## Sounds

A sound is one WAV in `/media/BOOT/veya/sounds/` (at most 20 s; longer ones are cut). The pings play
it at their pitch (Pitch 0 = as recorded); with no sound they are sines. The loaded sound is saved
with the patch.

**SOUNDS** (right shift on the main page): turn to choose, push an encoder or **LOAD** (right
shift) to load, **BACK** (left shift) to return. *(no sound)* goes back to sines. **DELETE** (soft
button 8), then again (**SURE?**) deletes the selected file; any other button keeps it.

**Make a sound** (the first line in SOUNDS): browse `/media/BOOT/samples`, push an encoder to open a
folder or pick a WAV (push again to unpick; push encoder 2 to pick the whole folder), up to 16 in
order. **MAKE** (right shift) joins them, each mixed to mono, into one sound named after their
folder, normalised, and loads it. **BACK** returns to SOUNDS.

You can also copy WAVs into `/media/BOOT/veya/sounds/` yourself.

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

Set MIDI in, channel and *note input* on Veya's MIDI page (TheTechnobear's system menu). Notes play
a ping (C4 = as set, velocity = loudness). MIDI clock (24 ppqn) steps the pattern on 16ths; MIDI
Start resets it. The MIDI input is remembered by name and reconnected when USB devices come up in
another order.

## Diagnostics

From a shell on the SSP: `touch /tmp/veya-debug` writes `/tmp/veya-state.txt` every 2 s
(sound, CPU, clock, patched inputs and outputs, MIDI); `rm /tmp/veya-debug` stops it.

## Building

```
core/      engine and sounds (plain C++17, no JUCE)
desktop/   veya-tests, veya-render
ssp/       the SSP plugin (TheTechnobear's framework)
scripts/   test.sh, build-ssp.sh, deploy.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

```
scripts/test.sh                  # engine + sound tests, build-desktop/render.wav
build-desktop/veya-render 8 out.wav 120 1 0.5 some.wav   # the pings playing a sound
scripts/build-ssp.sh             # -> build-ssp/veya.so
scripts/deploy.sh <ssp-host>     # -> /media/BOOT/plugins/veya.so, then restart the SSP
```
