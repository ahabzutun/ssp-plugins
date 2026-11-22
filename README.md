# Schwarm

A particle-network sampler for the Percussa SSP.

A pack of short sound fragments lives on screen as a swarm of particles. Each particle is one
fragment. Particles that are close to each other are linked. When a particle sounds, part of the
hit travels down one or two of its links and sets off a neighbour a little later, which may set
off its own neighbours, and so on. Motion patterns move the swarm around, so the links, and with
them the music, keep changing.

Design spec: https://claude.ai/artifact/AxUzzjUgm6eCfDuq3m569w

---

## Quick start

1. Add Schwarm to a slot and **patch Mix L and Mix R** to outputs (or into a mixer). The SSP only
   runs modules that are patched; until then the field says *not running*.
2. Right shift **PACKS**, pick a pack, right shift **LOAD**. No packs yet? Pick
   *+ new pack from samples* (see [Packs](#packs)).
3. Press soft buttons **1–6** to touch the swarm. Each press plays a particle; chains follow.
4. For sound without touching: AUTO page, **Auto** on. Schwarm plays phrases on the clock.
5. **STOP** (left arrow) silences everything and switches Auto off.

---

## The screen

```
 schwarm : particle-network sampler @ ahabzutun         (SSP title line)
 MELODIC  64 fragments                    apart  [====    ]  6 voices
 RING 3  1/10    pattern: orbit      o o o o ...  phrase 3   clock: internal 120 bpm
+--------------------------------------------------------------------------+
|     2                o --- O              3                               |
|   (  *  )      o --- o          1      ( *    )      o                    |
|        o        o     \   ( + * )            o           6               |
|     4        o         O       o       5               ( * )             |
+--------------------------------------------------------------------------+
 [ Ring 3 X ] [ Ring 3 Y ] [ Ring 3 Z ] [ Ring 3 angle ]   [1][2][3][4]
                                                          [5][6][H][N]
```

**Particles** (filled dots): one per fragment. Bigger = currently swelling; bright = just played,
with a soft halo while it rings. **Lines**: links. They light up as a hit runs along them. Orange
lines: one particle is borrowing sound from its neighbour (Borrow).

**Rings** (the numbered ellipses): up to six places in the 3D cloud where you play. Each ring
has a centre (X, Y, Z) and one **trigger point** on it (the dot). Triggering a ring plays the
particle nearest its trigger point (in 3D; of the 4 nearest, the closest that is not resting,
so triggering again walks through the neighbourhood). Move the point around the ring with
*Angle* (or turn all points with *Orbit*) and the same trigger walks through different sounds.
The ring you are editing is orange; a ring flashes when it is triggered.

Every ring also does:
- **gravity**: particles inside a ring are pulled towards its centre (*Pull*, SPACE page), fading
  out to twice its size, so the swarm gathers at the rings you placed;

and **ring 1** (with the cross) is also the **attractor**:
- **centre of the round patterns**: orbit, breathe, scatter, ring, spiral, pulse, vortex and
  planets turn around ring 1's centre. Move it and they follow;
- the **merging** state (Auto) pulls the swarm to it, and **Follow** moves it with the audio;
- **Touch circle** plays a particle anywhere inside it, by dice (closer to the cross = likelier).

**Status rows**: pack and fragment count; the state of the swarm (*apart*, *merging*, *returning*,
see Auto) with its energy bar; voices sounding; current page and pattern; in Auto, the 16 phrase
steps and the phrase number; the clock.

---

## Controls

Up / down change the parameter page; the four encoders change the four parameters shown.
Push an encoder while turning for fine steps.

| page    | encoder 1 | encoder 2   | encoder 3    | encoder 4   |
|---------|-----------|-------------|--------------|-------------|
| RING n  | Ring n X  | Ring n Y    | Ring n Z     | Ring n angle |
| RINGS   | Rings     | Size        | Inset        | Orbit /bar  |
| NETWORK | Reach     | Likeness    | Spread       | Rest        |
| MOTION  | Pattern   | Motion      | Rate         | Swell       |
| SOUND   | Stretch   | Grain ms    | Grain spread | Borrow      |
| TONE    | Pitch     | Delay       | Level        | Pan         |
| AUTO    | Auto      | Phrase bars | Hold         | Seed        |
| CLOCK   | Clock     | Int BPM     | Sync         | Motion sync |
| INPUT   | Follow    | Touch circle | Notes       | Velocity    |
| SPACE   | Depth     | View        | Pull         |             |

**RING n**: the ring you last triggered with a pad, or picked with **RING+** (right arrow).
There are six rings but only one RING page: it always shows the selected ring.
- *X / Y*: where the ring sits across / down the field; *Z*: its depth (0 = front, 1 = back).
  Ring 1's X/Y/Z are the old Attract X/Y/Z (same parameters, same CV inputs, same mappings).
- *Angle*: where the trigger point sits on the ring (0° = right, 90° = top, counter-clockwise).
  Map it to a fader and the same note walks around the ring.

**RINGS**: settings all rings share.
- *Rings*: how many are in use (1–6). The others are hidden, do not pull and do not play.
- *Size*: the rings' radius (0.02–0.6); also how far each ring pulls.
- *Inset*: 0 = trigger points on the ring, 1 = at the centre.
- *Orbit /bar*: turns every trigger point around its ring, in turns per bar (−2 to 2; negative =
  clockwise), with the clock (120 bpm without one). Reset puts the points back to their angles.

**NETWORK**: how hits travel.
- *Reach*: links per particle (2–6). More links = more possible paths.
- *Likeness*: 0 = links go to the nearest particles on screen; higher = to particles that also
  *sound* alike.
- *Spread*: how much of a hit is passed on. Low: single notes. Around 0.8: short chains.
  Above 1: long, branching cascades (Schwarm limits them, they always die out).
- *Rest*: how long a particle stays quiet after it played (0.02–2 s). A resting particle stores
  what reaches it and fires once rested. Long Rest = sparser, more varied; short = busier.

**MOTION**
- *Pattern*: 24 ways of moving the swarm (rest, orbit, clusters, tide, breathe, lattice, swirl,
  scatter, ring, spiral, pendulum, lanes, split, pulse, snake, blob, shear, vortex, rain, planets,
  weave, mirror, tangle, columns). Changing pattern blends over 2 s.
- *Motion*: 0 = particles stay at their home (placed by sound: brighter to the right, noisier
  lower down); 1 = they follow the pattern fully.
- *Rate*: speed of the pattern (0.15–3).
- *Swell*: how much particles grow when they play (and so how much they stretch, see Stretch).

**SOUND**
- *Stretch*: 0 = fragments play as recorded. Higher = after the first 20 ms (the attack stays
  intact) a fragment turns into overlapping grains and lasts up to 8× longer; bigger (swollen)
  particles stretch more.
- *Grain ms / Grain spread*: grain length (20–120 ms) and how much each grain wanders from the
  play position.
- *Borrow*: a stretched particle mixes in grains of its nearest neighbour when they are close.

**TONE**
- *Pitch*: −24 to +24 semitones (speed changes with it, like tape).
- *Delay*: how long hits take to travel along links (scaled by distance; 20 ms – 1 s).
- *Level*, *Pan* (on = position across the field sets the stereo position).

**AUTO**: Schwarm plays by itself.
- *Auto*: on = a 16-step phrase plays on the clock. Each step plays the particle nearest one of a
  few points in the field (skipping resting ones), and the chains do the rest.
- *Phrase bars*: how many bars a phrase repeats before Schwarm picks a new one (1–16).
  Each new phrase is chosen to differ from the last eight.
- *Hold*: keep the current phrase (motion and chains go on). After releasing Hold the next
  phrase comes at the end of the current one's bars (at once if they have already passed while
  held); press **Next** to change right away.
- *Seed*: picks a different sequence of phrases. The same seed and pack replay the same sequence.

In Auto the swarm also breathes on its own: *apart* (sparse, particles at home) → *merging*
(denser, more stretch and borrowing, pulled together) → *returning* (thin, quiet, recovering) →
*apart*. Busy playing uses up energy and moves it on; quiet lets it recover.

**CLOCK**
- *Clock*: auto (Clock input if patched, else MIDI clock if running, else internal), internal,
  clock in, midi.
- *Int BPM*: tempo of the internal clock.
- *Sync*: hits travelling along links arrive on the clock's 16ths.
- *Motion sync*: the swarm moves with the tempo (Rate 1.00 = speed at 120 bpm).

**INPUT**
- *Follow*: with audio in Follow L (and R), every onset in that audio touches the swarm, and the
  attractor follows the audio: brightness moves it across, loudness up and down.
- *Touch circle*: a trigger that plays a particle inside the circle. Turn the encoder to fire it;
  mainly here so MIDI learn can find it (see MIDI).
- *Notes*: what incoming MIDI notes do (note input on in the MIDI settings). *rings*: C, C#, D,
  D#, E, F trigger rings 1–6 (F# to B start over at ring 1; every octave is the same).
  *pitch*: every note triggers the selected ring, transposed by the note (C4 = as recorded, C5 =
  an octave up); the chain it starts keeps that transposition.
- *Velocity*: how hard the pads play (notes and gates bring their own).

**SPACE**: the swarm is three-dimensional, and depth is heard.
- *Depth*: how deep the swarm is. 0 = flat. Higher: particles spread front to back, links use the
  real 3D distance (so two particles on top of each other on screen can be far apart), and a
  particle further back sounds quieter and darker (at full Depth up to about half as loud, with
  the highs rolled off to ~1 kHz). Each fragment's home depth comes from its loudness: quiet
  fragments live at the back. Patterns move in depth too: the round ones tilt like a turning
  plate, breathe breathes front to back, the waves roll through, lattice gets a second layer
  with more than 64 fragments.
- *View*: turn the picture around the vertical axis (−180° to 180°). Only the picture turns; the
  sound stays the same, and the rings turn with the picture. At View 0 (from the front) depth shows as
  size and shade: smaller and dimmer = further back.

**Buttons**
- 1–6: trigger rings 1–6 (and select that ring for the RING page). 7: **Hold** (on/off).
  8: **Next** phrase.
- *Touch circle* has no button; it is on the INPUT page (encoder 2) for MIDI learn.
- Left arrow: **STOP**. Right arrow: **RING+** (select the next ring without playing it).
  Right shift: **PACKS** / **LOAD** / **MAKE**. Left shift: **BACK**.

---

## How triggering works

**What starts a hit.** A *touch* plays one particle, always at full strength, even if it is
resting:
- **a ring** (pad 1–6, Touch / Ring 2–6 inputs, notes): at its trigger point, the nearest of the
  4 closest particles that is not resting;
- **Touch circle**: a particle inside ring 1, by dice;
- **Follow**: every onset in the audio, at the spot the audio steers the attractor to;
- **Auto**: each step of the phrase, at its spot (nearest particle that is not resting).

**What a particle does when it plays.** It sounds its fragment (stretched by Stretch and Swell),
lights up, and rests for *Rest* seconds. Then it passes the hit on: one link, sometimes two
(more likely with high Spread), picked by dice with closer links more likely. What travels is
the hit's strength × *Spread*; it arrives after *Delay* × the length of the link (on the next 16th
with Sync).

**What a particle does when a hit arrives.** Awake: it plays at the strength that arrived
(quieter as the chain goes on) and passes it on again. Resting: it stores the hit and plays
once its rest is over, if enough was stored. A chain ends when the strength falls below 5 %,
after 12 links, or at the hit-rate limit (24 chain hits a second; touches do not count).

So: Spread sets how far chains go, Delay how fast they travel, Reach and Likeness which way, Rest
how often the same particle can sound, and the pattern which particles are neighbours right now.

---

## Inputs and outputs

| input | |
|---|---|
| Clock | 16th-note clock (trigger) |
| Reset | phrase back to step 1, travelling hits dropped |
| Touch | gate: triggers ring 1; the voltage sets velocity |
| Attract X, Attract Y | CV added to ring 1's X / Y (±5 V = ±half the field) |
| Motion, Stretch, Borrow | CV added to the knobs |
| Hold | gate: holds the phrase while high |
| Next | trigger: next phrase |
| Follow L, Follow R | audio for Follow |
| Stop | trigger: silence now. While high, nothing new sounds |
| Depth | CV added to Depth (+5 V = full) |
| Attract Z | CV added to ring 1's Z (±5 V = ±half the depth) |
| Ring 2 … Ring 6 | gates: trigger rings 2–6; the voltage sets velocity |
| Angle | CV added to every ring's angle (+5 V = a full turn): sweep it and the triggers walk round |

| output | |
|---|---|
| Mix L, Mix R | audio |
| Hit | 5 ms trigger whenever a particle plays |
| Hit X, Hit Y | position of the last particle that played (0–1, held) |
| Energy | the swarm's energy (Auto), 0–1 |
| Left zone, Right zone | Hit triggers for the left and right third of the field |

Hit, Hit X/Y and the zones are good for driving other voices from the swarm.

---

## MIDI

Schwarm takes MIDI in three ways. Set them on Schwarm's MIDI page (TheTechnobear's system menu).

**A setup that works well**
1. **MIDI in**: your controller or sequencer. Schwarm remembers it by name and reconnects when
   USB devices come up in another order.
2. **Channel**: give Schwarm its **own channel** (not "all"). On "all" every message meant for
   other modules reaches Schwarm too.
3. **Note input on** if you want to play it from keys or a sequencer: with *Notes* = *rings*,
   C–F trigger rings 1–6, velocity = loudness.
4. **Clock**: send MIDI clock and set Clock to *auto* or *midi* (24 clocks per quarter, Schwarm
   steps on 16ths). A MIDI Start resets the phrase when transport input is on in the MIDI settings.
5. **MIDI learn** (CC → parameter) for continuous controls. The most playable: the **angles**
   of the rings you trigger (the trigger walks round, so one note plays a moving melody of
   sounds), *Orbit*, *Inset*, ring 1 X / Y, *Size*, *Pull*, Motion, Spread, Stretch. Map a button
   to **Hold** or **Next** if you like.
6. **One trigger, a moving position**: one note (or a pad mapping, or a gate) on a ring, and its
   *Angle* on a fader or CV. The trigger always plays the ring's point; the fader moves it.
7. **Playing in key**: *Notes* = *pitch*. Notes trigger the selected ring at the note's pitch,
   and their chains follow in that key.

**Avoid** mapping a moving CC (an LFO) to the pads: every message becomes a trigger. Map the
LFO to an *Angle* instead, and trigger with notes.

The SSP keeps MIDI mappings by parameter position. New parameters are only ever added at the end
of the list, so mappings stay where they are across updates.

---

## Packs

A pack is a folder in `/media/BOOT/schwarm/packs/` with `audio.wav` (all fragments back to back),
`fragments.txt` (one line per fragment) and `pack.txt` (name and sources). Up to 128 fragments and
3 minutes of audio.

**On the module**: copy WAVs to `/media/BOOT/samples` (subfolders are fine). PACKS →
*+ new pack from samples*. Push an encoder to open a folder or pick a file (`*` = picked); push
encoder 2 to pick every WAV in the folder; encoder 4 sets the number of fragments. Right shift
**MAKE**: the pack is written (named after the folder) and loaded. Up to 32 files, the first 5
minutes of each.

**On a computer**:
```
python3 tools/schwarm-pack.py packs/mine a.wav b.wav --fragments 64 --name "mine"
scripts/deploy-packs.sh ssp-wifi packs
```

Material with clear attacks chops cleanly; long smooth sounds are cut evenly. Mixing a few
contrasting sources (a loop, a pad, a voice) gives the most interesting swarms.

---

## When something seems wrong

- **"not running – patch Mix L / Mix R"**: the SSP does not run unpatched modules.
- **It plays although nothing is touching it**: Auto is on, or something is coming in: the Touch,
  Follow or Ring inputs, MIDI notes, MIDI mappings on the pads.
- **The same sample over and over**: with a very short Rest every particle is awake again at once,
  so a pad keeps finding the same one; lengthen Rest a little. Or the circle holds only one or two
  particles: make Size bigger (RINGS page).
- **Hold seems to do nothing**: Hold keeps the phrase; the change only shows at the end of the
  phrase. Press Next.

**Diagnostics** (from a shell on the SSP):
```
touch /tmp/schwarm-debug   # every 2 s: /tmp/schwarm-state.txt (settings, inputs, MIDI, hits)
touch /tmp/schwarm-rec     # the next 10 s of Mix L/R in /tmp/schwarm-rec.wav
```
`rm /tmp/schwarm-debug` stops the state file.

---

## Building

```
core/      engine (plain C++17, no JUCE): Pack, PackMaker, Engine
desktop/   schwarm-tests, schwarm-render, schwarm-make, schwarm-bench
ssp/       the SSP plugin (TheTechnobear's framework)
tools/     schwarm-pack.py
scripts/   build-ssp.sh, deploy.sh, deploy-packs.sh, test.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

Next to this folder it expects `../kette` (its core provides the dice and the WAV reader) and
`../SSP-technobear`; `KETTE_ROOT` and `TB_SSP_ROOT` override both.

```
scripts/test.sh                  # engine tests
scripts/test.sh packs/mine       # + 30 s renders of auto and touch mode
scripts/build-ssp.sh             # -> build-ssp/schwarm.so
scripts/deploy.sh ssp-wifi       # -> /media/BOOT/plugins/schwarm.so, then restart the SSP
```
