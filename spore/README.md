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
| PLAY 1/13                             ORBIT  QUAD      | PULSE 1/8  INT           |
|   [1]                                       [2]        |       ___                |
|          .  o~~            o                           |   |  /   \  bell          |
|       o~~       O    +    (o)  o                       |  ||||/|    \     |  |     |
|           o         o~~           listener +          | |||||||||  ||  | | |  |  |
|   [3]   .                              [4]            |  64 partials, low -> high |
| cpu 18%                                                | RECORDS 61 partials 10 s |
+--------------------------------------------------------+--------------------------+
 [ Pitch ] [ Fine ct ] [ Time ] [ Position ]        [GATE][FREEZE][RESET][STILL]
                                                    [QUAD][PULSE][SAVE]
```

**The room** (left; it zooms out when Scale is above 1), seen from above with the front at the top: the listener in the middle, the
speakers as numbered squares in the corners (only 1 and 2 in stereo). Every sounding partial is a
dot: bigger = louder, whiter = noisier, with a short fading trail where it has been. A partial that
pulses gets an orange ring that widens as it fades.

**The partials** (right): one bar per partial, the lowest on the left, height = loudness; pulsing
partials flash orange. With pulses on, the orange curve is the pulse *bell*: the chance of each
partial firing. The small mark under the bars is the playhead in the map (orange while the gate is
high).

**Text**: the page top left, FREEZE / STILL next to it when on; field and quad / stereo top middle; pulse rate and the clock that
drives it top right; the loaded map bottom right; CPU load (or a message about the map) bottom left.

---

## Controls

Up / down change the parameter page; the four encoders change the four parameters shown. Push an
encoder while turning for fine steps.

| page     | encoder 1      | encoder 2    | encoder 3   | encoder 4  |
|----------|----------------|--------------|-------------|------------|
| PLAY     | Pitch          | Fine ct      | Time        | Position   |
| SPECTRUM | Tilt dB/oct    | Odd/Even     | Count       | Stretch    |
| SHAPE    | Formant oct    | Shift        | Contrast    | Blur       |
| CHORD    | Chord          | Type         | Mode        | Root st    |
| FILTER   | Filter         | Cutoff oct   | Slope dB    | Reso       |
| MAP      | Loop           | Slew         | Skew        | Noise      |
| GATE     | Attack s       | Decay s      | Spread      | LPG        |
| PULSE    | Amount         | Center       | Width       | Rate       |
| CLOCK    | Int BPM        | MIDI clk     | Clock in    | Notes      |
| SPACE    | Field          | Speed        | Theta deg   | Scale      |
| ROOM     | Home           | Distance     | Doppler     | Air        |
| MOD      | Mod            | Ratio        | Index       | Shimmer    |
| OUT      | Level          | Drive        | Seed        | Image      |
| LIMIT    | Limiter        | Ceiling dB   |             |            |

**PLAY**: what plays and how fast.
- *Pitch* (±48 semitones) and *Fine* (±100 cents): added to V/Oct and MIDI notes. 0 = the map's own
  pitch.
- *Time*: playhead speed through the map (ignored while FREEZE is on). 1 = as recorded, 0.5 = half speed, 0 = frozen on one
  moment, negative = backwards (−4 … 4).
- *Position*: where in the map the playheads start (0 = start, 1 = end). With Time at 0 it scans
  the map by hand or by CV.

**SPECTRUM**: which partials, how loud.
- *Tilt*: dB per octave above the fundamental. Negative = darker, positive = brighter.
- *Odd/Even*: +1 takes out the even harmonics (hollow, clarinet-like), −1 the odd ones (above the
  fundamental). In between: partly.
- *Count*: how many partials sound, from the lowest (1–64). Fewer = purer, and less CPU.
- *Stretch*: pulls the partials apart (+) or together (−) from the fundamental: bells, metal.

**SHAPE**: reshaping the spectrum as a whole. Loudness stays the same whatever you do here.
- *Formant*: moves the spectrum's colour (its envelope: where it is loud and where quiet) up or
  down by up to two octaves while every pitch stays where it is: a voice turned into a child or a
  giant, a vowel turned into another. The **Formant** input adds 1 V/oct.
- *Shift*: adds the same number of Hz to every partial (in fractions of the played fundamental, so
  it follows the pitch). The partials stop being harmonics: bells, metal, radio. Negative values
  pull them down.
- *Contrast*: above 0 the loud partials get louder and the quiet ones quieter (peaky, whistling,
  glassy); below 0 the spectrum flattens (thin, buzzy, airy).
- *Blur*: each partial takes on some of its neighbours' level: a soft, smeared, choir-like colour.

**CHORD**: the spectrum turned into a chord. *Chord* is how far: 0 = the sound as it is, 1 = all
the way, anything between is a glide from one to the other (try the **Chord** input: +5 V = the
whole way).
- *Mode*:
  - **snap**: every partial moves to the nearest note of the chord (in any octave), so the timbre
    itself becomes the chord, a chord-coloured cloud.
  - **split**: the partials are dealt out to the chord's notes in turn and each share is
    transposed to its note: the sound itself plays the chord. Each voice keeps the sound's colour.
- *Type*: octaves, fifths, sus2, sus4, major, minor, maj7, min7, dom7, dim, aug, add9, min9, quartal,
  cluster, harmonics (snap: every partial onto an exact harmonic of the root, which makes noisy or
  stretched sounds pure again).
- *Root*: the chord's root in semitones above or below the played pitch (V/Oct and notes move it
  too). The screen shows the chord and how far into it you are.

**FILTER**: a filter on the partials. Spore works out a gain for every partial from its pitch, so
the filter costs nothing per sample and has no filter noise of its own.
- *Filter*: **off**, **lowpass**, **highpass** or **bandpass**.
- *Cutoff*: in octaves above the played fundamental (−2 … 8), so it follows V/Oct and MIDI notes
  like a keytracked filter: at 3 the cutoff is the 8th harmonic whatever note plays. The **Cutoff**
  input adds 1 V/oct. The screen shows the cutoff in Hz (top right).
- *Slope*: 6 … 48 dB per octave.
- *Reso*: a peak a quarter octave wide at the cutoff, up to +12 dB.

A lowpass at 2–4 octaves is the quickest cure for harsh highs, especially on bright maps.

**MAP**: how the map is read.
- *Loop*: **off** plays the map once per gate; **on** loops it; **gate** loops while the gate is
  high, then plays to the end.
- *Slew*: smooths the steps of the map: 0 = as analysed, up = blurred, glassy.
- *Skew*: high partials run faster (+) or slower (−) than low ones, so the sound smears in time.
- *Noise*: each partial's noise band (0 = pure sines, 1 = as analysed, 2 = noisier still). The noise
  level follows the knob evenly (0.1 = a tenth of the analysed noise), and changes glide smoothly.

**GATE**: how partials open and close. Gate, MIDI notes and the GATE button all open them.
- *Attack*: time to open (s). *Decay*: time to fade to −60 dB after the gate falls (s).
- *Spread*: high partials fade sooner (−) or later (+) than low ones (up to 4× either way).
- *LPG*: **on** = vactrol-style gates: quick to open, a soft tail, and closing dulls the sound
  because high partials close first. **off** = plain envelopes.

**PULSE**: partials firing by chance. Button **PULSE** turns pulses on.
- On each pulse every partial fires with a chance given by the *bell*: *Amount* is the chance at
  its top, *Center* where the top sits (0 = lowest partial, 1 = highest), *Width* how wide it is.
  A partial that fires opens and fades like a short gate (Attack, Decay, Spread).
- *Rate*: a pulse every 1/32, 1/16T, 1/16, 1/8T, 1/8, 1/4T, 1/8., 1/4, 1/4., 1/2, 1/1 or 2/1
  (T = triplet, . = dotted). The clock is the Clock input if patched, else MIDI clock if it is
  running, else *Int BPM* (CLOCK page).

**CLOCK**: what drives the pulses.
- *Int BPM*: the clock when no Clock input or MIDI clock is there.
- *MIDI clk*: what one MIDI clock message is worth. **24 ppqn** is standard MIDI clock (24 per
  quarter note). Sources that send one message per step, such as Teletype's `I2M.CLK`, need
  **16ths**, **8ths** or **quarters** to match what they send; with 24 ppqn they make pulses far
  too rare.
- *Clock in*: the same for a trigger at the Clock input (default **16ths**).
- MIDI Stop pauses the pulses even if the clock keeps running (many setups send clock all the
  time); MIDI Start or Continue lets them run again. The screen then shows *MIDI STOPPED*.
- *Notes*: what a MIDI note does. **gate+pitch**: opens the gate while held and sets the pitch
  (as a keyboard). **pitch**: only sets the pitch, until the next note; the sound is played by
  pulses, the Gate input or GATE. **off**: notes are ignored. In every mode the pitch of the last
  note stays after its release, so a decaying sound does not jump back.
- A coarse clock cannot be divided finer than it ticks: with Clock in at *quarters*, Rate 1/16
  still pulses once per trigger.

**SPACE**: how the partials move. Button **STILL** stops them where they are.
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

In **stereo** there are no speakers behind you, so partials behind are drawn a little quieter and
darker (up to about −4 dB and a gentle high cut straight behind): a partial turning around you
still sounds like it moves. For clear left–right movement in stereo, *Home* **cluster** or **line**
moves the sound as one body; **ring** spreads the partials all around, so the whole sound stays
wide and only shifts its balance as it turns.

**MOD**: colouring the partials.
- *Mod*:
  - **FM**: phase modulation of each of the lowest 16 partials by a sine at *Ratio* × the
    partial's own frequency: sidebands, bells, growl. (The upper partials are left alone: they
    would mostly alias, and it keeps the cost down.)
  - **Ring**: one ring modulator on the whole sound, at *Ratio* × the played fundamental, so it
    follows the pitch. Nearly free.
- *Ratio*: 0.25–8. Whole numbers keep it harmonic.
- *Index*: FM: the depth (0 = off, and no CPU). Ring: the mix from dry to fully ring-modulated.
- *Shimmer*: every partial drifts slowly and randomly in pitch, up to ±25 cents: chorus, beating,
  a living surface. Costs nothing extra.

**OUT**:
- *Level*: output level. A full map peaks around 0.8 at 0.5. With the limiter on, nothing passes the
  ceiling however high Level goes; with it off, a soft clipper rounds off peaks above ±0.5.
- *Drive*: saturation. With the limiter on it saturates just under the ceiling (louder and denser, but
  never over it); with it off it pushes into the soft clipper.
- *Seed*: the dice for random homes, drift and pulses: the same seed gives the same behaviour.
- *Image*: how strongly timing places partials left and right. Besides being louder on the side it
  sits, a partial reaches that side earlier: up to 0.7 ms between left and right at 1, as between
  two ears. That is what makes positions and movement clear, in stereo especially. 0 = level only.

**LIMIT**: a safety limiter on all four outputs, on by default, so a loud freeze, a big chord or a
high Level can't hurt your ears or the modules after Spore.
- *Limiter*: on/off. It looks 1.5 ms ahead and turns all outputs down together (the room image stays
  put), then comes back over 150 ms. Below the ceiling the sound passes untouched, only 1.5 ms later.
- *Ceiling dB*: the highest peak Spore sends, −24 to 0 dB (0 dB = full scale, ±5 V-ish on the SSP).
  Default −6 dB leaves headroom for whatever follows (a compressor such as Thrum, a mixer).
- While the limiter works, the room shows **LIMIT −x dB** (orange beyond −6 dB). If it is orange all
  the time, turn *Level* down instead: a limiter working that hard flattens the dynamics.

**Buttons**: **GATE** (held = gate high), **FREEZE** (see below), **RESET** (partials home), **STILL** (the partials stop moving in the room), **QUAD** (on =
four outputs, off = stereo on Out 1 and 2), **PULSE** (pulses on), **SAVE** (the frozen spectrum as a map
and a WAV, see below). FREEZE and STILL show in orange
at the top of the screen while they are on.

**FREEZE** captures the partials as they sound at that moment (pitch, level, noise; brought to the
same loudness as the map plays at, so a quiet moment comes up and a dense one does not get louder)
and makes that snapshot the sound: a new instrument. Gates, MIDI notes and pulses
play it; V/Oct, MIDI notes and Pitch transpose it; the filter, tilt, space and modulation shape it.
Time, Position and Loop no longer matter, and a new gate does not restart anything. Switch FREEZE
off and on again (or send a new rising edge into the **Freeze** input) for a new snapshot. Freeze
while the map sounds: if it is silent at that moment, Spore keeps listening and captures as soon
as something sounds.

What stays still and what moves: the snapshot fixes *which* partials there are and their balance.
How loud each one sounds right now still moves with gates and pulses, the LPG, its distance from
you as the field moves it (Distance, Air) and the filter. The bars show the live level; while
frozen, the snapshot itself is drawn as still outlines behind them. For a fully still sound: STILL
on (or Speed 0), PULSE off, a held gate.

**SAVE** (soft button 7, while frozen) keeps the snapshot two ways:
- as a map, `/media/BOOT/spore/maps/frozen/<map>-frozen-<n>.utu`: load it from MAPS (folder
  *frozen*) to play that spectrum again any time, also with FREEZE off;
- as a sample, `/media/BOOT/samples/spore/<map>-frozen-<n>.wav`: 4 s with the gate held plus the
  decay, as it sounds now (space, filter, modulation; pulses left out), stereo, 24 bit, normalised
  to −1 dBFS. Use it in Hypha's pack maker, Surge's kit maker, GRID, or Spore's own map maker.

The bottom of the screen says what was saved. A saved patch also keeps the freeze: it comes back
frozen with the same snapshot.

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
| Clock | clock for the pulses: one trigger = a 16th by default (*Clock in*, CLOCK page) |
| Freeze | gate: high = FREEZE (together with the button); each rising edge takes a new snapshot |
| Cutoff | 1 V/oct, added to the filter's Cutoff |
| Chord | +5 V = the whole way into the chord, added to Chord |
| Formant | 1 V/oct, added to Formant |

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
3. **Notes**: Spore reads notes on its own channel itself (the system menu's *note input* does
   not need to be on). C4 (note 60) = the map's own pitch. With *Notes* = **gate+pitch** (CLOCK
   page) a note opens the gate and sets the pitch: the last key held wins, releasing it falls back
   to a key still down, velocity sets the level (20 % … 100 %). With **pitch** notes only set the
   pitch: for example Teletype's clock (`I2M.CLK`) drives the pulses and `I2M.N` notes choose the
   pitch they play at.
4. **Clock**: MIDI clock drives the pulses when no Clock input is patched. Standard MIDI clock is
   24 per quarter note; for sources that send one message per step set *MIDI clk* (CLOCK page).
   MIDI Start restarts the count.
5. **MIDI learn** (CC → parameter): *Position*, *Tilt*, *Speed*, *Theta*, *Center*, *Index* and
   *Shimmer* are the most playable.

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

All 64 partials cost the most; *Count* is the quickest way down. FM (Index above 0) adds about a
tenth; Ring and Shimmer cost next to nothing. Stereo saves little. The status line bottom left shows
the average load (*cpu N %*, the share of each audio block's time over the last second).

The title line shows this module's own CPU load on the right: *CPU 3.2%* is the average over the
last second, *peak 9%* the slowest single audio block of the last two seconds (orange from 50%, red
from 80%), and *CPU idle* when the module gets no audio (not patched). 100% would mean a block took
as long as the audio it made. The SSP's own meter shows the whole patch block by block, so it jumps;
these numbers are for this module alone, and steadier.

---

## When something seems wrong

- **"not running – patch Out 1 / Out 2"**: the SSP does not run unpatched modules.
- **Silence with a map loaded**: is the gate open (GATE, Gate input, a note)? Loop *off* plays the
  map once per gate; Count may be low; Position near 1 with Loop off starts at the end.
- **It keeps sounding although nothing else plays**: PULSE is on and a clock is running (MIDI
  clock keeps coming from many setups even when stopped). Switch PULSE off, or send MIDI Stop.
- **Silence with PULSE on**: no gate is needed, but *Amount* or *Width* may be small, or the bell's
  *Center* sits where the map has no partials (look at the bars).
- **It sounds hissy**: turn *Noise* down (MAP page). Some maps are noisy by nature.
- **Clicks with FM**: high Index with a high Ratio aliases; lower Index or Ratio.
- **Pulses far too rare with MIDI clock**: set *MIDI clk* (CLOCK page) to what your source sends;
  most sequencers send 24 ppqn, Teletype's I2M.CLK one message per call.
- **Too loud / distorted further down the chain**: check LIMIT is on and lower *Ceiling dB*; the
  next module sees no peak above it. Distortion *in* Spore with the limiter on comes from *Drive*.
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
