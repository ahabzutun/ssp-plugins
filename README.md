# Schwarm

A particle-network sampler for the Percussa SSP. A pack of short fragments lives as a swarm of particles in a 2D field. Particles that are close to each other (in the field, and by how alike they sound if Likeness is up) are linked. When one sounds, part of the hit travels down one or two of its links and sets off the neighbours after a delay that grows with distance. Motion patterns move the swarm around, so the links and the music keep changing.

Spec: https://claude.ai/artifact/AxUzzjUgm6eCfDuq3m569w

## Layout

```
core/      engine (plain C++17, no JUCE): Pack.h/.cpp, Engine.h/.cpp
desktop/   schwarm-tests, schwarm-render (offline renderer)
ssp/       the SSP plugin (TheTechnobear's framework)
tools/     schwarm-pack.py: audio files -> pack folder
scripts/   build-ssp.sh, deploy.sh, deploy-packs.sh, test.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

Next to this folder it expects `../kette` (its core provides the dice and the WAV reader) and `../SSP-technobear`. `KETTE_ROOT` and `TB_SSP_ROOT` override both.

## Use

```
scripts/test.sh                                  # engine tests
python3 tools/schwarm-pack.py packs/mine a.wav b.wav --fragments 48
scripts/test.sh packs/mine                       # tests + 30 s renders of auto and touch mode
scripts/build-ssp.sh                             # -> build-ssp/schwarm.so
scripts/deploy.sh ssp-wifi                       # -> /media/BOOT/plugins/schwarm.so
scripts/deploy-packs.sh ssp-wifi packs           # -> /media/BOOT/schwarm/packs/<name>
```

Restart the SSP after deploying the plugin.

## On the SSP

Main view: the field on top, one row of four parameters below. Up/down change the page:

| page    | 1         | 2           | 3      | 4        |
|---------|-----------|-------------|--------|----------|
| PLAY    | Attract X | Attract Y   | Radius | Velocity |
| NETWORK | Reach     | Likeness    | Spread | Rest     |
| MOTION  | Pattern   | Motion      | Rate   | Swell    |
| SOUND   | Stretch   | Grain ms    | Grain spread | Borrow |
| TONE    | Pitch     | Delay       | Sync   | Level    |
| AUTO    | Auto      | Phrase bars | Hold   | Seed     |
| SETUP   | Clock     | Int BPM     | Pan    | Follow   |

Soft buttons: 1-6 touch fixed spots in the field (top row left/middle/right, bottom row left/middle/right), 7 Hold (latching), 8 Next phrase. Right shift: PACKS, then LOAD in the pack list; left shift: BACK.

Inputs: Clock, Reset, Touch (gate; touches at the attractor, level = velocity), Attract X/Y, Motion, Stretch, Borrow (CV, added to the knob), Hold (gate), Next (trigger), Follow L/R (audio: onsets touch the swarm, brightness and level steer the attractor when Follow is on).

Outputs: Mix L/R, Hit (5 ms trigger per sounding particle), Hit X/Y (held), Energy, Left zone / Right zone (hit triggers for the outer thirds of the field).

MIDI: notes touch the field (C2 left to C6 right, at Attract Y), MIDI clock and start drive the clock when Clock is `auto` or `midi`. The MIDI input is saved by name, so it reconnects when USB devices come up in another order.

Clock `auto` uses the Clock input if it is patched, else MIDI clock if it is running, else the internal clock.
