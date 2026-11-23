# Spore

A spectral-spatial voice for the Percussa SSP.

Spore plays a sound as up to 64 partials: sine waves, each with its own band of noise, its own
gate and its own place in a room. The partials come from a *map*, an analysis of a recorded sound
(how loud, how high and how noisy every partial is, moment by moment). Fields move the partials
around the listener; each partial is panned between four speakers (or two), quietens with
distance and bends in pitch as it moves towards or away from you. Gates, MIDI notes and
probabilistic pulses wake the partials up.

> **Status:** new (November 2026). The engine is tested on the desktop; the module itself has not
> been tried on hardware yet. Reports welcome.


## About

Spore is inspired by **Sumu** by Madrona Labs (https://madronalabs.com), an additive synthesizer
whose partials each have their own oscillator, gate and position in space, played from maps made
with Madrona's analysis app *Vutu*. Spore is an original design for the SSP: its own engine and
code, the SSP's encoders and CV, quad outputs from the start, pulses on a clock, maps made on the
module. No Sumu code or presets are used. Spore reads `.utu` files, the open text format Vutu
writes, so maps made with Vutu work here too.

---

## Quick start

1. Add Spore to a slot and **patch Out 1 to Out 4** to four speakers (front left, front right, rear
   left, rear right), or only **Out 1 and Out 2** with **QUAD** off for stereo. The SSP only runs
   modules that are patched; until then the screen says *not running*.
2. Hold **GATE** (soft button 1), patch a gate into **Gate**, or play a MIDI note. You hear the
   built-in map: 48 harmonics of 110 Hz, slowly breathing, turning around you.
3. Right shift **MAPS**: pick a map and push an encoder (or LOAD). No maps yet? Pick
   *+ new map from a sample* (see [Maps](#maps)).
4. SPACE page: try the fields. ROOM page: where the partials start (Home).
5. For sound without a gate: PULSE page, button **PULSE** on. Partials fire by chance on the clock.

---

## The screen

```
 spore : spectral-spatial voice @ ahabzutun                        (SSP title line)
+--------------------------------------------------------+--------------------------+
| PLAY 1/9                              ORBIT  QUAD      | PULSE 1/8  INT           |
|   [1]                                       [2]        |       ___                |
|          .  o~~            o                           |   |  /   \  bell          |
|       o~~       O    +    (o)  o                       |  ||||/|    \     |  |     |
|           o         o~~           listener +          | |||||||||  ||  | | |  |  |
|   [3]   .                              [4]            |  64 partials, low -> high |
| cpu 18%                                                | RECORDS 61 partials 10 s |
+--------------------------------------------------------+--------------------------+
 [ Pitch ] [ Fine ct ] [ Time ] [ Position ]        [GATE][HOLD][RESET][FREEZE]
                                                    [QUAD][PULSE]
```

**The room** (left), seen from above with the front at the top: the listener in the middle, the
speakers as numbered squares in the corners (only 1 and 2 in stereo). Every sounding partial is a
dot: bigger = louder, whiter = noisier, with a short fading trail where it has been. A partial that
pulses gets an orange ring that widens as it fades.

**The partials** (right): one bar per partial, the lowest on the left, height = loudness; pulsing
partials flash orange. With pulses on, the orange curve is the pulse *bell*: the chance of each
partial firing. The small mark under the bars is the playhead in the map (orange while the gate is
high).

**Text**: the page top left; field and quad / stereo top middle; pulse rate and the clock that
drives it top right; the loaded map bottom right; CPU load (or a message about the map) bottom left.

---

## Controls

Up / down change the parameter page; the four encoders change the four parameters shown. Push an
encoder while turning for fine steps.

| page     | encoder 1      | encoder 2    | encoder 3   | encoder 4  |
|----------|----------------|--------------|-------------|------------|
| PLAY     | Pitch          | Fine ct      | Time        | Position   |
| SPECTRUM | Tilt dB/oct    | Odd/Even     | Count       | Stretch    |
| MAP      | Loop           | Slew         | Skew        | Noise      |
| GATE     | Attack s       | Decay s      | Spread      | LPG        |
| PULSE    | Amount         | Center       | Width       | Rate       |
| SPACE    | Field          | Speed        | Theta deg   | Scale      |
| ROOM     | Home           | Distance     | Doppler     | Air        |
| MOD      | Mod            | Ratio        | Index       |            |
| OUT      | Level          | Drive        | Seed        | Int BPM    |

**PLAY**: what plays and how fast.
- *Pitch* (±48 semitones) and *Fine* (±100 cents): added to V/Oct and MIDI notes. 0 = the map's own
  pitch.
- *Time*: playhead speed through the map. 1 = as recorded, 0.5 = half speed, 0 = frozen on one
  moment, negative = backwards (−4 … 4).
- *Position*: where in the map the playheads start (0 = start, 1 = end). With Time at 0 it scans
  the map by hand or by CV.

**SPECTRUM**: which partials, how loud.
- *Tilt*: dB per octave above the fundamental. Negative = darker, positive = brighter.
- *Odd/Even*: +1 takes out the even harmonics (hollow, clarinet-like), −1 the odd ones (above the
  fundamental). In between: partly.
- *Count*: how many partials sound, from the lowest (1–64). Fewer = purer, and less CPU.
- *Stretch*: pulls the partials apart (+) or together (−) from the fundamental: bells, metal.

**MAP**: how the map is read.
- *Loop*: **off** plays the map once per gate; **on** loops it; **gate** loops while the gate is
  high, then plays to the end.
- *Slew*: smooths the steps of the map: 0 = as analysed, up = blurred, glassy.
- *Skew*: high partials run faster (+) or slower (−) than low ones, so the sound smears in time.
- *Noise*: scales each partial's noise band (0 = pure sines, 1 = as analysed, 2 = twice as noisy).

**GATE**: how partials open and close. Gate, MIDI notes and the GATE button all open them.
- *Attack*: time to open (s). *Decay*: time to fade to −60 dB after the gate falls (s).
- *Spread*: high partials fade sooner (−) or later (+) than low ones (up to 4× either way).
- *LPG*: **on** = vactrol-style gates: quick to open, a soft tail, and closing dulls the sound
  because high partials close first. **off** = plain envelopes.

**PULSE**: partials firing by chance. Button **PULSE** turns pulses on.
- On each pulse every partial fires with a chance given by the *bell*: *Amount* is the chance at
  its top, *Center* where the top sits (0 = lowest partial, 1 = highest), *Width* how wide it is.
  A partial that fires opens and fades like a short gate (Attack, Decay, Spread).
- *Rate*: a pulse every 1/16 … 1/1 of the clock. The clock is the Clock input if patched, else
  MIDI clock if it is running, else *Int BPM* (OUT page).

**SPACE**: how the partials move. Button **FREEZE** stops them where they are.
- *Field*:
  - **rotate**: the whole room turns around you (clockwise for positive Speed).
  - **orbit**: every partial turns at its own speed, the high ones faster, so the ring smears.
  - **drift**: each partial wanders around its home, pulled back to it.
  - **wave**: partials swing front to back around home, the wave travelling up the spectrum.
  - **gyre**: two counter-rotating whirls left and right whose border sways, handing partials
    from one to the other.
- *Speed*: −1 … 1 (rotate: turns per second).
- *Theta*: turns the whole picture (degrees).
- *Scale*: gathers the partials around you (< 1) or spreads them out (> 1).

**ROOM**: where partials start, and what distance does. Button **RESET** sends them home.
- *Home*: **ring** (lowest in front, going clockwise), **line** (across the front, low left to
  high right), **grid** (8 × 8), **cluster** (a small cloud in front), **random** (from Seed).
- *Distance*: how much quieter far partials are.
- *Doppler*: pitch bends as partials move towards (up) or away from you (down). 0 = real speed of
  sound (a room is too small to hear it), 1 = a slow-motion world where it is obvious.
- *Air*: far partials lose their highs.

**MOD**: a modulator for every partial.
- *Mod*: **FM** (phase modulation: sidebands) or **AM** (tremolo-like amplitude modulation).
- *Ratio*: the modulator's frequency as a multiple of each partial's (0.25–8). Whole numbers keep
  it harmonic.
- *Index*: amount. 0 = off (and no CPU). FM roughly doubles the cost of the partials.

**OUT**:
- *Level*: output level. A full map peaks around 0.8 at 0.5; above ±0.5 a soft clipper rounds it off.
- *Drive*: pushes into the soft clipper.
- *Seed*: the dice for random homes, drift and pulses: the same seed gives the same behaviour.
- *Int BPM*: the pulse clock when no Clock input or MIDI clock is there.

**Buttons**: **GATE** (held = gate high), **HOLD** (playheads stop; the sound keeps playing the
moment they are on), **RESET** (partials home), **FREEZE** (the field stops), **QUAD** (on = four
outputs, off = stereo on Out 1 and 2), **PULSE** (pulses on).

**Shift buttons**: right shift **MAPS**, left shift **ABOUT**. Both together open the SSP's system
screen (MIDI settings and MIDI learn).

---

## Inputs and outputs

±5 V on the SSP = ±1.0. Gates and triggers are high above about 1 V.

| input | |
|---|---|
| Gate | gate: opens the partials, restarts the playheads on a rising edge |
| V/Oct | 1 V per octave, added to Pitch |
| Time | +5 V = +4 on Time |
| Position | +5 V = the whole map |
| Tilt | +5 V = +12 dB/oct |
| Center | +5 V = the whole range of the pulse bell |
| Speed | +5 V = +1 on Speed |
| Theta | +5 V = 180° |
| Reset | trigger: partials home |
| Clock | 16th-note clock for the pulses |

| output | |
|---|---|
| Out 1–4 | audio: front left, front right, rear left, rear right (stereo: Out 1 and 2) |
| Env | how loud the partials are together, 0 … 5 V |
| Centroid | the brightness: the loudness-weighted pitch of the partials, 1 V/oct around the map's fundamental |
| Pulse | 5 ms trigger whenever a pulse fires a partial |
| Lo, Hi | loudness of the lower and the upper 32 partials, 0 … 5 V |

Env, Centroid, Lo and Hi follow the sound: patch them to filters, VCAs or other voices.

---

## MIDI

Set MIDI on Spore's page of the SSP's system screen (both shifts).

1. **MIDI in**: your controller or sequencer. Spore remembers it by name and reconnects when USB
   devices come up in another order.
2. **Channel**: give Spore its **own channel** (not "all").
3. **Notes**: a note opens the gate and sets the pitch; C4 (note 60) = the map's own pitch.
   The last key held wins; releasing it falls back to a key still down. Velocity sets the level
   (20 % … 100 %).
4. **Clock**: MIDI clock drives the pulses when no Clock input is patched (24 clocks per quarter,
   pulses counted in 16ths). MIDI Start restarts the count.
5. **MIDI learn** (CC → parameter): *Position*, *Tilt*, *Speed*, *Theta*, *Center* and *Index* are
   the most playable.

The SSP keeps MIDI mappings by parameter position. New parameters are only ever added at the end of
the list, so mappings stay where they are across updates.

---

## Maps

A map is a `.utu` file: for each partial, breakpoints of time, amplitude, frequency and noisiness.
Spore keeps them in `/media/BOOT/spore/maps/` (subfolders are fine) and packs each map into 64
lanes when it loads (tracks that start and stop share lanes; more than 64 at once are left out, and
the screen says how many).

**Choosing**: right shift **MAPS** lists the built-in map and every map on the card; push an encoder
or **LOAD**. The loaded map is marked `>`. **Deleting**: select a map and push soft button 8
(DELETE) twice; the first push only asks (SURE?).

**On the module**: copy WAVs to `/media/BOOT/samples`. MAPS → *+ new map from a sample*. Push
encoder 1 to open a folder or pick a file (`*`). Encoder 2 sets the *resolution* (how close partials
may be, in Hz: lower finds more, closer partials and takes longer), encoder 3 the *floor* (how far
below the loudest peak a partial may be), encoder 4 how many seconds of the file to use (default 10,
up to 30). Right shift **MAKE**: Spore analyses the file (a progress bar; several seconds for 10 s of
sound), saves `<name>.utu` (numbered if the name exists, never overwriting) and loads it.

**On a computer** (the same analysis, so the maps are the same):
```
build-desktop/spore-analyse sound.wav                       # -> sound.utu next to it
build-desktop/spore-analyse sound.wav out.utu resolution=20 floor=-70 seconds=20
scripts/deploy-maps.sh out.utu more-maps/ --host <ssp-host>  # or to the SD card in the Mac
```

**From Vutu**: Madrona Labs' Vutu exports `.utu` files; copy them to the maps folder. (Spore reads
the format as Madrona's own *img2utu* script writes it; Vutu exports should load the same way.)
*img2utu* (https://github.com/madrona-labs/img2utu) also turns pictures into maps.

Good material: sustained, pitched sounds (voices, strings, bowed metal, a held chord) make the
clearest maps; noisy and percussive sounds make cloudier ones, which can be beautiful with pulses.

---

## CPU

All 64 partials cost the most; *Count* is the quickest way down. FM or AM (Index above 0) roughly
doubles the cost of the partials. Stereo saves little. The screen shows the load, bottom left
(*cpu N %*, the share of each audio block's time).

---

## When something seems wrong

- **"not running – patch Out 1 / Out 2"**: the SSP does not run unpatched modules.
- **Silence with a map loaded**: is the gate open (GATE, Gate input, a note)? Loop *off* plays the
  map once per gate; Count may be low; Position near 1 with Loop off starts at the end.
- **Silence with PULSE on**: no gate is needed, but *Amount* or *Width* may be small, or the bell's
  *Center* sits where the map has no partials (look at the bars).
- **It sounds hissy**: turn *Noise* down (MAP page). Some maps are noisy by nature.
- **Clicks with FM**: high Index on high partials aliases; lower Index, Count or Ratio.
- **A map does not load**: the bottom of the screen says why; the old map keeps playing.

**Diagnostics** (from a shell on the SSP):
```
touch /tmp/spore-debug   # every 2 s: /tmp/spore-state.txt (CPU, map, patched I/O, MIDI, pulse clock)
```
`rm /tmp/spore-debug` stops it.

---

## Building

```
core/      engine (plain C++17, no JUCE): Map (.utu), Engine, Analyse
desktop/   spore-tests, spore-render, spore-analyse, spore-bench
ssp/       the SSP plugin (TheTechnobear's framework): processor, main view, maps browser, map maker
scripts/   test.sh, build-ssp.sh, deploy.sh, deploy-maps.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

It uses `../surge` from this repository (Surge's core provides the dice and the WAV reader), and a
checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) next to the repository
(`../SSP-technobear`); `KETTE_ROOT` and `TB_SSP_ROOT` override both.

```
scripts/test.sh                  # engine tests + a 10 s quad render (build-desktop/render.wav)
build-desktop/spore-render 12 out.wav [map.utu | harmonic] field=1 speed=0.15 pulses=1 ...
build-desktop/spore-bench        # rough cost of one voice
scripts/build-ssp.sh             # -> build-ssp/spore.so
scripts/deploy.sh <ssp-host>     # -> /media/BOOT/plugins/spore.so, then restart the SSP
```

`spore-render` takes every setting as `key=value` (see the top of `desktop/render.cpp`) and writes a
4-channel WAV (2 with `quad=0`).
