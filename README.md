# Surge

A chain-reaction drum machine for the Percussa SSP (formerly called *Kette*). Eight drum boxes are wired together;
each wire has a probability, a delay and a velocity, so patterns build themselves and keep changing.
All randomness is seeded, so a pattern can be locked and recalled exactly.

Design spec: https://claude.ai/artifact/BYCNCE2fDdHqBALb7xVtnF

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
- A checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) with submodules, by default at
  `../SSP-technobear` (override with `TB_SSP_ROOT`)

## Build

```
scripts/test.sh                 # engine tests + render presets/example.kette to a WAV
scripts/build-ssp.sh            # cross-compile -> build-ssp/surge.so
scripts/deploy.sh <ssp-ip>      # scp to /media/BOOT/plugins on the SSP (or SD card at /Volumes/BOOT)
```

## Plugin

Inputs: Clock (1 pulse per 16th), Reset, Fire 1-8, Density CV, Chaos CV.
Outputs: Mix L/R, Trig 1-8.

Main screen:
- up/down: parameter pages (density/chaos/lock/seed, clock/BPM/level, MIDI notes 1-4, 5-8)
- soft buttons 1-8: hit boxes 1-8 (lands on the next step)
- right shift: KITS (kit chooser: encoder or up/down to pick, push or LOAD to load, BACK to leave;
  its second line, *+ new kit from samples*, opens the kit maker; soft button 8 DELETEs the
  selected kit folder: push it twice, the first push only asks)
- left shift: WIRES (the wire editor)

Clock: auto (clock input if patched, else MIDI clock if running, else internal), or forced internal / clock in / MIDI.
MIDI notes fire boxes; each box has its own note (default General MIDI drums: 36-42 and 46). Turn on note input in the plugin's MIDI settings.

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
wire 1 2 80 2 100  from, to, probability %, delay steps, velocity %
```
