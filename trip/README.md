# Trip

A 4-channel field-recording player for the Percussa SSP. Sixteen stereo or mono recordings run at
once as seamless endless loops on a 4×4 grid; an X/Y cursor morphs through them, each sits somewhere
in a quad room around you, and the master goes through a multimode filter and a digital degrade
(a bad MP3, a call falling apart).

## Quick start

1. Copy `trip.so` to `/media/BOOT/plugins/` and restart the SSP.
2. Make a pack: on the module, right shift **PACKS** → first line **+ make a pack from a samples
   folder** → pick a folder of WAVs → right shift **MAKE**. It builds the loops and loads the pack.
   (Or on a computer with `trip-pack`, see below.)
3. Add Trip to a patch and **patch its outputs**: Front L/R and Rear L/R for the room, or Mix L/R
   for stereo. The SSP only runs modules that are patched; until then the screen says *not running*.
4. Turn **X** and **Y** (page 1): the cursor walks over the grid and you hear the cells around it.

## The screen

- **Grid (left):** the 16 cells with their recordings' names. A cell lights up as much as you hear
  it; the bar along its bottom shows where its loop is. The orange cross is the cursor; while GLIDE
  is still taking it somewhere, a ring marks the target. With SPREAD above 0 a rounded square shows
  exactly the area that is heard.
- **Room (middle):** seen from above, you in the middle, the four speakers in the corners. Each
  recording is a pair of dots (its stereo channels, WIDTH apart), larger when louder; the fainter
  ones behind are the REAR copies. The orange mark shows how far the room has turned.
- **Right:** the pack, its loops, messages (loading, errors), how the room moves and on which clock,
  HOLD / WANDER / DEGRADE when on, underruns if the card couldn't keep up, the filter's curve, the
  page. The title line shows this module's CPU (average and peak).

## Controls

Up / down change the page; the four encoders change the four values (push while turning: fine).

| page | encoder 1 | encoder 2 | encoder 3 | encoder 4 |
|---|---|---|---|---|
| MORPH | **X** grid column 1-4 | **Y** grid row 1-4 | **Spread** how many cells around the cursor (0 = the four around it, 100 % = all) | **Glide** seconds the cursor takes to get there |
| LOOPS | **Speed** tape speed 0.25-2x | **Drift** each loop at its own slightly different speed (up to ±0.5 %) | **Wander** now and then a loop crossfades to another place in itself (off .. every few seconds) | **Level** |
| ROOM | **Rotate** turns the room (Hz, ± = direction) | **Width** how far apart a recording's two channels sit (0-180 deg) | **Rear** a copy of each recording, half a loop later, behind you | **Sync** free, or one turn per 1-16 bars of the clock |
| FILTER | **Mode** LP → BP → HP → notch, morphing | **Cutoff** 20 Hz - 20 kHz | **Res** | **Drive** saturation before the filter |
| DEGRADE | **Codec** a lower and lower bitrate | **Loss** a connection failing | **Rate** 48 / 24 / 16 / 12 / 8 kHz | **Mix** dry / wet |
| MIDI | **Grid notes** notes C3 - D#4 jump to the cells (off by default) | **Prog change** program change n loads pack n (off by default) | | |

Soft buttons:

| HOLD | JUMP | SCATTER | FILTER | DEGRADE | < Pack | Pack > |
|---|---|---|---|---|---|---|
| the X / Y inputs are ignored (the cursor stays where the encoders put it) | glide to a random other cell | every loop wanders now | filter on / off | degrade on / off | previous pack | next pack |

Right shift: **PACKS** (main view) · **LOAD** (packs) · **MAKE / CANCEL** (make).
Left shift: **ABOUT** (main view) · **BACK** elsewhere. Both shifts together: the SSP's MIDI learn.

### The degrade

It sits after the filter, on all four channels, and is switched on with its button (it adds 21 ms of
delay while on; switching crossfades).

- **Codec:** the sound is coded in 21 ms frames and 25 bands. Turning it up, quiet bands drop out
  and stay out for 40-300 ms (and, higher up, bands above 2 kHz drop at random): the rectangular
  tiles of a starved codec. The remaining detail is quantised coarsely (holes, swirl, smeared
  attacks) and the top closes in (about 9 kHz at 60 %, 4 kHz at 100 %). Each pair is coded as mid /
  side, the side more coarsely, so the stereo image narrows like a low-bitrate MP3.
- **Loss:** a connection failing, in the order calls fail. From the bottom: water (scrambled phases,
  wobbling levels, bands blinking out); from 20 % stutters (a few ms repeated, with hard clicky edges
  from 60 %); from 25 % lost packets, concealed as decoders do it (a watery wash that fades to silence
  if the gap lasts); from 35 % spectral freezes (the last good sound held as a still, smeared wash for
  up to 2 s while its top edge glides); from 50 % stuck-buffer tones (a fraction of a millisecond
  looping: beeping harmonics over a dropout); and the pumping of a call app's noise gate and auto-gain
  (at most +4 dB).
- **Rate:** a cheap filter and sample-and-hold down to 8 kHz, with some aliasing left in.
- **Mix:** the dry signal is delayed to match, so mixing doesn't comb.

## Inputs and outputs

| # | input | |
|---|---|---|
| 1, 2 | **X, Y** | added to the encoders (5 V = across the whole grid); ignored with HOLD |
| 3 | **Spread** | added |
| 4 | **Speed** | 1 V/oct |
| 5 | **Rotate** | 5 V = +0.5 Hz |
| 6 | **Cutoff** | 1 V/oct |
| 7 | **Res** | added |
| 8, 9 | **Codec, Loss** | added |
| 10 | **Jump** | trigger |
| 11 | **Scatter** | trigger |
| 12 | **Next pack** | trigger |
| 13 | **Clock** | 16th notes, for Sync; without it MIDI clock is used if one comes in |

| # | output | |
|---|---|---|
| 1-4 | **Front L, Front R, Rear L, Rear R** | the room |
| 5, 6 | **Mix L, Mix R** | a stereo fold-down (front + rear) |

## MIDI

- **Notes C3 - D#4** (middle C = C4 = 60): jump to cells 1-16 (with GLIDE), when **Grid notes** is
  on (MIDI page; off by default, so notes meant for other modules don't move the cursor).
- **Program change n:** load pack n (in name order), when **Prog change** is on (off by default).
- Both listen to Trip's MIDI channel; on channel 0 (omni) to every channel.
- **MIDI clock:** the room's Sync when nothing is patched to Clock; MIDI Start re-anchors it.
- Everything else through the SSP's MIDI learn. Give Trip its own channel (omni = channel 0 takes all).
- The MIDI input is remembered by its name, so it reconnects when USB devices come up in another order.

## Packs

```
/media/BOOT/trip/packs/<name>/
  pack.trip       one line per slot: loop, source, start, length, xfade, gain (dB), angle (deg), distance
  loops/01.wav    the built loops, 48 kHz 16-bit, mono or stereo
```

Cells go row by row: 1-4 the top row. Each cell's place in the room starts from the grid (top row in
front, bottom row behind, left column left …); change `angle` (0 = front, + = clockwise) and
`distance` (0 = between two speakers, 1 = all four) in `pack.trip` with any text editor, or `gain`
to balance loud and quiet recordings.

**Making a pack** turns each recording into a loop once: the end is chosen where the sound matches the
start (loudness first, then level and brightness, then aligned to the sample), and the tail is
crossfaded into the head with a curve that suits how alike the two ends are. Loops are streamed from
the card while playing (about 28 MB of RAM whatever their length), so long recordings are fine and
the longer they are the less you hear the repeat.

- **On the module:** PACKS → *+ make a pack from a samples folder*. It opens in
  `/media/BOOT/samples` and lists folders and WAVs. Turn an encoder to move; push to open a folder
  (*..* goes up, as far as `/media/BOOT`) or to pick a WAV (push again to unpick). Picks from any
  folders become cells 1-16 in the order you pick them; *+ all WAVs here* adds a whole folder,
  *x clear picks* starts over, the right side shows the grid they make. Encoder 2 sets the longest
  loop (whole recordings, of which at most 8 minutes are read, or 1-20 minutes), encoder 3 the
  crossfade; MAKE builds and loads the pack. It is named after the folder if all picks come from one,
  else `picks-<date>-<time>` (never overwriting a pack); afterwards the screen lists what came of
  each recording ("uneven" = its loop point may be heard: a recording that gets much louder or
  quieter towards its end).
- **On a computer:** `build-desktop/trip-pack <pack-folder> rec1.wav rec2.wav … [--max s]
  [--xfade s]`, then `scripts/deploy-packs.sh ssp-wifi <pack-folder>` (or copy the folder to the card).
  Same code as the module, same loops; it prints a report per loop.

Short recordings (under a minute) loop audibly; a loop needs at least 3 s. Any WAV works (8-32 bit,
float, any sample rate; it is resampled to 48 kHz).

## Troubleshooting

- **Silent:** patch an output. Is a pack loaded (name on the right)? Is the cursor over empty cells
  (dark)? Is LEVEL up?
- **"underruns" on the screen:** the card didn't deliver in time; the affected loop fades for a moment
  instead of clicking. A slow or nearly full card, or many big packs being copied at the same time.
  (Loops are read in big batches, 0.75 s per playhead at a time, by a low-priority thread, so card
  reading doesn't delay the audio, at any Speed.)
- **A loop point is heard:** the recording gets louder or quieter towards its end, or is short; make
  the loop shorter (encoder 2 in MAKE) or trim the recording.
- **The degrade does nothing:** its button (DEGRADE) switches it on; Mix at 0 is all dry.

## Diagnostics

From a shell on the SSP (`ssh root@ssp-wifi`):

- `touch /tmp/trip-debug` → `/tmp/trip-state.txt` every 2 s: CPU, card MB/s, underruns, frames the
  degrade lost, the 16 cells (level / loop position), patched inputs and outputs, MIDI (device,
  channel, notes C3 - D#4 and program changes seen per channel, what they did). `rm` to stop.
- `touch /tmp/trip-snap` → the next screen frame in `/tmp/trip-screen.raw` (1600 × 480, BGRA).
- A crash of the SSP's audio host while Trip is loaded → `/media/BOOT/trip/crash.log` (signal, pc / lr,
  backtrace, module map). `arm-linux-gnueabihf-addr2line -f -C -e build-ssp/trip.so <pc - trip.so's
  base address>` names the line.

CPU on the SSP: about 4 % of a core with four cells heard, 12-15 % with all sixteen at full spread,
about 3 % more with the degrade on.

## Building

```
scripts/test.sh          # desktop: engine tests and the tools below
scripts/build-ssp.sh     # -> build-ssp/trip.so (cross-compiled; first build a few minutes for JUCE)
scripts/deploy.sh <ssp-host>
```

Desktop tools (`build-desktop/`):

| tool | |
|---|---|
| `trip-pack <dir> <wav>…` | make a pack (see Packs) |
| `trip-render <dir> <seconds> <out.wav> [options]` | play a pack offline: 4 channels + `-stereo.wav`; `--path circle/walk/sweep/still`, every control as an option (`--spread`, `--codec`, `--loss` …); `--seam <slot>` renders 8 s either side of one loop point |
| `trip-bench` | CPU of the engine; cross-build it (`build-arm`) and run it on the SSP |
| `trip-stress <dir> [s]` | the engine with real audio / worker / UI threads; build with `-fsanitize=thread` or `address` |

Code: `core/` is the engine in plain C++ (no JUCE): `Wav`, `LoopBuilder`, `Stream` (card streaming),
`Dsp.h` (morph, room, filter), `Degrade`, `Pack`, `PackMaker`, `Engine`. `ssp/` is the plugin on
TheTechnobear's SSP framework. Trip is an original design; AGPL-3.0 like the rest of this repository.
