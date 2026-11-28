# Trip

A 4-channel field-recording player for the Percussa SSP: 16 stereo or mono recordings run at once
as endless loops on a 4×4 grid, an X/Y cursor morphs through them, the mix is placed in a quad room
and goes through a multimode filter (and, from milestone 4, a digital degrade: bad MP3, broken call).

**Status: milestones 1-3 done** (engine, plugin I/O, screen and pack browser), running on the SSP.
Next: milestone 4, the degrade (Codec, Loss, Rate, Mix are in place but silent). The full manual
comes with milestone 6.

## On the module

- Patch Front L/R and Rear L/R (the room), or Mix L/R (a stereo fold-down). Nothing runs unpatched.
- Pages: MORPH (X, Y, Spread, Glide), LOOPS (Speed, Drift, Wander, Level), ROOM (Rotate, Width, Rear,
  Sync), FILTER (Mode, Cutoff, Res, Drive), DEGRADE (Codec, Loss, Rate, Mix).
- Buttons: HOLD (X/Y CV ignored), JUMP, SCATTER, FILTER, DEGRADE, < Pack, Pack >.
- Right shift: PACKS (encoders choose, push or LOAD loads); left shift: ABOUT / BACK.
- MIDI: notes C3-D#4 jump to the 16 cells, program change n loads pack n, MIDI clock for the room sync.
- Inputs: X, Y, Spread, Speed (1 V/oct), Rotate, Cutoff (1 V/oct), Res, Codec, Loss, Jump, Scatter,
  Next pack, Clock (16ths).
- Diagnostics: `touch /tmp/trip-debug` -> `/tmp/trip-state.txt` every 2 s (CPU, card MB/s,
  underruns, the 16 cells); `touch /tmp/trip-snap` -> the next screen in `/tmp/trip-screen.raw`
  (1600 x 480 BGRA); a crash of the host process -> `/media/BOOT/trip/crash.log` (pc / lr / backtrace;
  `arm-linux-gnueabihf-addr2line -f -C -e build-ssp/trip.so <pc - base of trip.so>`).

## Desktop tools

```
scripts/test.sh                                   # builds the tools, runs the engine tests

build-desktop/trip-pack <pack-dir> <rec.wav>...   # up to 16 recordings, grid order row by row
    [--max <s>] [--xfade <s>] [--seed <n>]        # --max 0 (default): keep whole recordings

build-desktop/trip-render <pack-dir> <seconds> <out.wav> [options]
    --path circle|walk|sweep|still  --x v --y v  --spread v --glide s
    --speed v --drift v --wander v --level v  --rotate hz --width v --rear v
    --mode v --cutoff v --res v --drive v --nofilter  --seed n
build-desktop/trip-render <pack-dir> --seam <slot> <out.wav>   # one slot, 8 s around its loop point
```

`trip-pack` prints a line per loop: length, crossfade, how alike the two ends are (correlation),
the level difference across the seam and how far the search moved the end. A level difference of
more than a few dB means a recording too short or too uneven for a clean loop.

`trip-render` writes the four room channels (FL FR RL RR) and a stereo fold-down (`-stereo.wav`).
`trip-bench` measures the engine's CPU (run it on the SSP: see desktop/bench.cpp), `trip-stress` runs
it with real audio, worker and UI threads (build with `-fsanitize=thread` or `address`).

## Packs

```
/media/BOOT/trip/packs/<name>/
  pack.trip       one line per slot: loop, source, start, length, xfade, gain, angle, distance
  loops/01.wav    built loops, 48 kHz 16-bit
```

## How it works

- **Loops** are built once (`core/LoopBuilder`): the end point is chosen where the sound matches the
  start (overall loudness, level and brightness envelopes, then sample alignment), and the tail is
  crossfaded into the head with a curve between equal-power and equal-gain, depending on how
  correlated the two ends are.
- **Streaming** (`core/Stream`): every slot has three playheads (main, the WANDER target, the REAR
  copy half a loop later), each with a 3 s ring buffer that the worker thread fills from the card;
  about 28 MB in all. An empty ring fades the slot instead of clicking and counts an underrun.
- **Morph** (`core/Dsp.h`): bilinear over the four cells around the cursor at SPREAD 0, a wider tent
  up to the whole grid at SPREAD 1, equal-power. Empty cells stay quiet.
- **Room**: each slot has an angle and distance (from the pack); stereo sources are a pair WIDTH
  apart; ROTATE turns the room; REAR mirrors the offset copy behind the listener.
- **Filter**: Cytomic-style SVF on all four channels, MODE morphs LP → BP → HP → notch, DRIVE before it.
