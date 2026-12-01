# Sora

A quad live spectral freeze and morph for the [Percussa SSP](https://www.percussa.com/). Four
channels run through a high-resolution STFT (1024 to 16384 points, overlap 4, 8 or 16). Freeze any
channel at any moment: its sound is captured as **partials** (every peak of the averaged spectrum,
with its exact frequency, its phase and the shape of its bins) and played on, without the input.
Each channel keeps four frozen **layers** (A–D), and the morph moves through them as a front that
sweeps across the spectrum while each partial glides toward its partner in the next layer.
**Room** lets the frozen partials leave their channel and spread around the four outputs by pitch,
turning slowly. **Frosts** save frozen layers as WAVs and load any WAV as a layer.

## Quick start

1. Add Sora, patch **In FL..RR** and **Out FL..RR** (a channel runs when its output is patched).
2. **Frz FL** (soft button 1), or a gate into **Frz FL**: the channel freezes over the Fade time.
   With *Freeze: captures* a freeze captures into the layer under the morph position.
3. **GRAB** (right shift) or a trigger into **Capture** captures layers while the sound goes on
   (*Target*: the next layer per channel, or A–D). Turn **Morph** to move between them.
4. **ROOM** page: Room on, Spread and Rotate.
5. **FROSTS** (right arrow): save a layer as a frost, load one into any channel and layer.

## Pages

Up / down change the page; the encoders change the four parameters shown (push while turning for
fine steps).

| page | encoder 1 | encoder 2 | encoder 3 | encoder 4 |
|---|---|---|---|---|
| MORPH | Morph (A..D) | Front (edge width) | Flow (glide to the partner) | Glide s |
| SHAPE | Blur | Thin | Tilt | Shift st |
| FREEZE | Fade s | Drift | Capture (frames averaged) | Mix |
| LAYERS | Target | Freeze (captures / holds) | Front dir | Output |
| ROOM | Room | Spread | Rotate | |
| SETUP | FFT size | Overlap | Notes (MIDI shifts) | Shape (all / frozen only) |

- **Front** and **Flow**: the morph is a front sweeping across frequency (up or down, *Front dir*).
  Where it has passed, a partial has become its partner in the next layer. Flow 1 glides each
  partial's frequency there; Flow 0 crossfades in place.
- **Drift** lets each frozen partial's pitch wander slowly (up to ±60 cents).
- **Shape** *frozen only*: Tilt / Thin / Blur leave live channels alone, which then need no inverse
  FFT at all.
- **Room**: each frozen partial starts at its channel's speaker. Spread fans the partials by pitch
  (0 = on the speaker, 1 = low to high once around the ring), Rotate turns the field (±0.25 turns
  per second). Panning is constant-power between the two neighbouring outputs and uses only the
  patched outputs; with two patched, the ring is those two. A channel with only its input patched
  still freezes into the room. Live sound stays on its channel.

Soft buttons: **Frz FL / FR / RL / RR**, **Frz all**, **Capture**, **Clear** (all layers). Right
shift **GRAB**, left arrow **BYPASS**, right arrow **FROSTS**, left shift **ABOUT**, both shifts
MIDI learn.

The screen shows per channel the freeze amount, the layers (partial count, morph marker) and the
spectrum it plays. On the right is the **room seen from above**: every frozen partial is a dot at
its place, low pitches near the centre, louder ones brighter, one colour per source channel.

## Frosts

A frost is a WAV: a frozen layer played for 6 s, in `/media/BOOT/samples/sora/` (so other modules can
use it as a sample). Loading analyses the WAV the way a capture does, at the current FFT size: frosts
load at any size, and **any WAV put in that folder** loads as a frozen layer.

FROSTS screen: soft buttons 1–4 choose the target channel, 5 steps the target layer, 8 deletes (push
twice). LOAD (encoder push or right shift) puts the selected frost into the target layer at the
next hop, without a click, even while the channel plays frozen. The first line saves the target
layer as a new frost (`FL-B-001.wav` …).

**With the patch:** every captured layer is also kept as the short piece of input it was captured
from, in `/media/BOOT/sora/layers/`. The patch names a file for every layer (that piece, or the frost
it was loaded from), and loading the patch brings the layers back. Changing the FFT size or overlap
analyses all layers again at the new size.

## Inputs and outputs

| input | what |
|---|---|
| In FL, FR, RL, RR | audio |
| Frz FL, FR, RL, RR | gate: freeze while high |
| Capture | trigger: capture into the target layer on every running channel |
| Morph | 0..5 V = 0..3 layers, added to the Morph knob |
| Shift | 1 V/oct for the frozen partials |

Out FL, FR, RL, RR. MIDI notes shift the frozen partials (note − 60 semitones, *Notes: shift*).

## CPU

Latency N + hop (16384 / 16: 363 ms). The work of a frame is spread over its hop and the channels are
interleaved, so every host block carries about the same load. A fully frozen channel needs no
analysis; while its sound holds still it renders a frame only every overlap/4 hops, and its live
path stops. Several instances spread their step grids over the hop. On the SSP at 16384 / 16
(share of one core, average): 2 channels frozen about 2 %, 4 live about 12 %, 4 frozen (Drift 0.1)
about 8 %.

## Desktop tools

`scripts/test.sh` builds and runs the engine tests and renders `build-desktop/render.wav`,
`morph.wav` and `room.wav` (4 channels). In `build-desktop/`:

- `sora-render` renders a WAV or the test sound with freezes, grabs and morphs on a timeline
- `sora-frost [--size N] [--overlap O] [--frames K] [--from S] [--seconds S] in.wav out.wav`: a frost
  from any WAV
- `sora-bench`, `sora-prof`: CPU per setting and per part of the work (also cross-built for the SSP)
- `sora-levels`, `sora-residual`: frozen loudness and the noise floor between partials

## Building

```
scripts/build-ssp.sh     # -> build-ssp/sora.so
```

See the repository README for the SDK and TheTechnobear's framework.

## Credits

FFT: [PFFFT](https://bitbucket.org/jpommier/pffft) by Julien Pommier (BSD-style licence, in
`core/third_party/pffft`). Built on [TheTechnobear's SSP framework](https://github.com/TheTechnobear/SSP).
