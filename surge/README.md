# Surge

A chain-reaction drum machine for the Percussa SSP (formerly called *Kette*). Eight drum boxes are wired together;
each wire has a probability, a delay and a velocity, so patterns build themselves and keep changing.
All randomness is seeded, so a pattern can be locked and recalled exactly.


## Layout

| Folder | What |
| --- | --- |
| `core/` | The engine: plain C++17, no JUCE, no SSP. Graph, dice, scheduler, preset text format, test voices |
| `desktop/` | Native tests (`surge-tests`), the offline renderer (`surge-render`) and the kit maker (`surge-make`) |
| `ssp/` | The SSP plugin, built on TheTechnobear's SSP framework |
| `toolchain/` | Cross-compile toolchain file (Apple clang + homebrew `arm-linux-gnueabihf-binutils`) |
| `presets/` | Preset text files (`.kette`, the format kept its old name) |

## Requirements

- SSP buildroot in `~/SDKs/buildroot/arm-rockchip-linux-gnueabihf_sdk-buildroot`
- `brew install cmake ninja arm-linux-gnueabihf-binutils`
- A checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) with submodules, by default
  next to this repository (`../SSP-technobear`; override with `TB_SSP_ROOT`)

## Build

```
scripts/test.sh                 # engine tests + render presets/example.kette to a WAV
scripts/build-ssp.sh            # cross-compile -> build-ssp/surge.so
scripts/deploy.sh <ssp-ip>      # scp to /media/BOOT/plugins on the SSP (or SD card at /Volumes/BOOT)
```

## Plugin

Inputs: Clock (pulses; *Clock in* says what one is worth, default a 16th), Reset, Fire 1-8 (fire the box
at once, voltage = velocity; not in *Mode* sequencer), Density CV, Chaos CV, Pause (a trigger starts a pause),
Throw (a gate: throws while high), Run (a gate: plays while high, stops while low; overrides Play).
Outputs: Mix L/R, Trig 1-8 (rolls ratchet them too), Box 1-8 (each box's sound on its own, for stems),
Send (what goes into the reverb, for a reverb module).

Main screen (up/down: parameter pages, five on screen at a time, the list scrolls; soft buttons 1-8 hit
boxes 1-8, at once):

| page | encoders |
| --- | --- |
| 1 | density, chaos, lock, seed |
| 2 | mode, clock, BPM, swing |
| 3 | MIDI clk, clock in, notes, pitched |
| 4 | root, ctl notes |
| 5 | damage (saturation, then bit-crush), flood (most pulses in flight, 0 = no limit), restart (when the chain dies, light the start box after 1-8 steps or a random rest), start box |
| 6 | pauses (how often the beat falls away; above 70 % they get longer too), pause gap (least steps between pauses), pause max (longest pause), return hit (chance of a hard hit when the beat comes back) |
| 7-8 | how often each kind of pause comes up: cut, hold, throw, tape stop, rush, half time; pause now; notes out |
| 9 | reverb (internal / send out / both), reverb size, reverb level, throw |
| 10 | level, take length, save take |

- right shift: KITS (kit chooser; soft button 1 there: PATTERNS; its second line, *+ new kit from samples*,
  opens the kit maker; soft button 8 DELETEs the selected kit folder: push it twice, the first push only asks)
- left shift: WIRES (the wire editor); right shift there: BOX (the box settings of the from box)

**Play / stop.** The right arrow button in the main view (PLAY / STOP), the *play/stop* control (MIDI-learn a
button: each press toggles), the Run input, the play note (*Ctl notes*), or MIDI transport: stop (`I2M.STOP`), start (`I2M.START`, from
bar 1) and continue (`I2M.CONT`, from where it is). Stopping is immediate and lets the sounds ring out. The
clock is counted while stopped, so with an outside clock (MIDI or Clock in) a start comes in on the next
bar, on the beat; with the internal clock it starts at once. *Play* is saved with presets and snapshots.

**Pauses.** Now and then the beat falls away for a few steps: *cut* (the sound drops, the chain runs on unheard),
*hold* (the chain freezes, then comes back knocked off the bar), *throw* (the last hit rings out in reverb),
*tape stop* (slows and sinks), *rush* (double speed), *half time*. The return hit plays the boxes a pattern
names (`return`), kick and snare by default. The Pause input and *pause now* start one by hand.

**BOX** (soft buttons pick the box; up: sound, down: behaviour; push an encoder for the default):
sound: tune, decay, level, reverb send / behaviour: start (pattern, off, bar, half, beats, offbeats, thirds, 8ths), split or pick
(fire every wire, or pick one of them and let the leftover chance end the chain), roll chance, rolls as
(roll, flam, burst, accel, rit, stutter, triplet) / midi: the box's note.

**Reverb and throws.** Every box has a reverb send (BOX, sound row). *Throw* (the Throw gate input, or the
throw control, best MIDI-learned to a button) sends every hit that starts while it is held into the
reverb, with its whole tail; hits after letting go are dry again. The *throw* pause does the same with the
dry sound cut. *Reverb* chooses where the reverb is: *internal* (a stereo reverb mixed into Mix L/R),
*send out* (nothing internal: the Send output carries the send, patch it into a reverb module), or both.

**PATTERNS** (from KITS, soft button 1): `.kette` files in `/media/BOOT/surge/patterns/`: the wiring plus every
setting above. LOAD loads one, the first line saves what is playing as a new file, soft button 8 deletes.

**Takes.** The mix of the last 5 minutes is always kept. *Save take* writes the last 30 s / 1 / 2 / 5 min
of it to `/media/BOOT/surge/takes/` as a 16-bit WAV. It is lost when the module is unloaded.

**Notes out**: every sound also goes out as a MIDI note (the box's note) on the chosen channel, to the
plugin's MIDI out.

**Playing it: clock, mode, notes.** These work like every drum module in this repository (they come
from `common/drumio`, see its README).

- *Mode*: **sequencer** (only the start boxes and restarts light the chain; notes, Fire inputs are
  ignored), **triggers** (no start boxes or restarts: only what comes in from outside starts chains),
  **both** (default). Outside hits sound at once, never quantised; their wires answer from the step
  they are closest to. The screen's soft buttons play in every mode.
- *Clock*: **auto** (default: the Clock input if patched, else MIDI clock while it runs, else *BPM*),
  **own bpm** (ignores every clock), **midi**, **clock in**. *MIDI clk* and *Clock in* say what one
  pulse is worth: 24 ppqn, 1/32, 1/16, 1/8, 1/4 (Teletype's `I2M.CLK` sends one pulse per call); 8ths
  and quarters are split into 16ths. Switch on clock (and transport, for start) input in the plugin's
  MIDI settings; the MIDI channel doesn't matter for clock.
- *Notes* (read by Surge itself: the SSP's note input can stay off; velocity counts): **drum map**
  (each box its own note, BOX midi row; default General MIDI drums 36-42 and 46) or **pitched**
  (every note plays the *Pitched* box, retuned: *Root*, default 60 = C4, plays it at its tune).
- *Ctl notes* (default C1 = 24, *off* = none): 24 play / stop, 25 reset, 26 pause now, 27 throw
  (held). They work in every mode.

From older patches: *Clock* starts on **auto**, the box notes and BPM carry over; *MIDI clk* starts
on 24 ppqn.

## CPU meter

The title line shows this module's own CPU load on the right: *CPU 3.2%* is the average over the
last second, *peak 9%* the slowest single audio block of the last two seconds (orange from 50%, red
from 80%), and *CPU idle* when the module gets no audio (not patched). 100% would mean a block took
as long as the audio it made. The SSP's own meter shows the whole patch block by block, so it jumps;
these numbers are for this module alone, and steadier.

## Kits

A kit is a folder of WAVs in `/media/BOOT/surge/kits/<kit name>/` on the SSP card.
Files named `1-...wav` to `8-...wav` go to that box; other WAVs fill the free boxes alphabetically.
Boxes without a sample use the built-in test sound. Max 10 s per sample; any rate, bit depth or channel count.
The kit is saved with the SSP preset.

### Making a kit on the module

Copy WAVs to `/media/BOOT/samples` (subfolders are fine). KITS → *+ new kit from samples*.
Push an encoder to open a folder or pick a file (`*` = picked; push encoder 2 to pick every WAV
in the folder), then right shift **MAKE**. The kit is written to `/media/BOOT/surge/kits`, named
after the folder (or the file), and loaded.

- A short file (up to 1.5 s) is one hit, used as it is; so is a longer one whose first attack is
  its loudest (a kick with a long tail, a cymbal).
- Other long files (a loop, a break, a recording) are chopped at their attacks; each hit runs to
  the next attack, at most 2 s.
- Every hit is listened to (low end, brightness, noise, tone, decay, the bursts of a clap) and goes
  to the box of the drum it sounds most like, laid out as on a General MIDI kit, which is also
  where Surge's default MIDI notes are:

  | box | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  | --- | --- | --- | --- | --- | --- | --- | --- | --- |
  | sound | kick | rim / click | snare | clap | perc | tom | closed hat | open hat / cymbal |
  | note | 36 | 37 | 38 | 39 | 40 | 41 | 42 | 46 |

  The loudest, most typical hit wins each box. With 8 or more hits every box is filled: a box
  whose drum is missing gets the hit that comes closest, and box 5 (perc) takes the hit least
  like the other seven. With fewer hits, boxes stay free (test sounds).
- The file names say what went where (`7-hat tech-drums 23.wav`), so a kit can be fixed by
  renaming; silence at the start and the quiet tail are trimmed, every hit is set to -1 dB peak.

Up to 32 files, the first 2 minutes of each. On a computer, `surge-make <kit-folder> a.wav b.wav ...`
does the same (`SURGE_KIT_DEBUG=1` prints what it measured and how each hit scored per box).

### Other ways

`scripts/make-kits.py <folder>` synthesizes two starter kits (surge-clean, surge-damaged).
`scripts/deploy-kits.sh <ssp-ip> <folder>` copies kit folders to the SSP.
`surge-render <preset> <bars> <bpm> <out.wav> <kit-folder>` renders a preset with a kit on the desktop.

## Preset format

```
seed 1234          master seed
lock 4             0 = off, else 1, 2, 4, 8 bars
density 1.0        0..2
chaos 0.2          0..1
seeds 1 x.......x.......   box (1-8), 16 steps
wire 1 2 80 2 100  from, to, probability %, delay steps (0-16), velocity %
```

Optional lines (left out at their defaults): `bpm 170`, `swing 0.1`, `damage 0.3`, `flood 12`,
`restart rnd 1` (off / steps / rnd, then the start box), `pauses 0.5`, `pause-gap 8`, `pause-max 8`,
`pause-mix 1 1 .6 .4 .3 .3` (cut hold throw stop rush half), `return 0.6 1 3` (chance, boxes),
`reverb 0.6 0.7` (size, level), `box 3 mode pick start beats roll 0.2 flam tune -2 decay 0.6 level 0.8 send 0.3`.

### CRD Machine presets

`scripts/crd-presets.py "<path>/CRD Machine.vst3"` turns the factory presets of your copy of CRD Machine
(or an exported presets `.json`) into patterns in `presets/crd/` (git-ignored: they are CRD's, not ours).
Its boxes go to Surge's boxes by sound, as the kit maker lays out a kit; a preset with more than 8 boxes
loses its quietest. Copy them to `/media/BOOT/surge/patterns/`.
