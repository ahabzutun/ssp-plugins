# Hypha

A particle-network sampler for the Percussa SSP.

A pack of short sound fragments lives on screen as a swarm of particles. Each particle is one
fragment. Particles that are close to each other are linked. When a particle sounds, part of the
hit travels down one or two of its links and sets off a neighbour a little later, which may set
off its own neighbours, and so on. Motion patterns move the swarm around, so the links, and with
them the music, keep changing.


## About

Hypha is a homage to **MYCEL** by voboku (https://voboku.gumroad.com/l/mycel), an experimental
particle-network sampler for the desktop: imported audio chopped into fragments that live as a
three-dimensional network, where touching one sets off its neighbours, and moving, swelling and
coming close melt the sounds into each other. A mycelium is the whole network of a fungus; a
hypha is one of its threads. Hypha is that idea grown on a Eurorack module: its own code and its
own decisions (CV and gates, the SSP's encoders, MIDI, packs made on the module, a clock-driven
Auto), with MYCEL's look (the contour cloud), its controls and its way of blending as the model.
No MYCEL code is used; its published design notes were the guide. Hypha was called *Schwarm*
while it was being built.

---

## Quick start

1. Add Hypha to a slot and **patch Mix L and Mix R** to outputs (or into a mixer). The SSP only
   runs modules that are patched; until then the field says *not running*.
2. Right shift **PACKS**, pick a pack, right shift **LOAD**. No packs yet? Pick
   *+ new pack from samples* (see [Packs](#packs)).
3. Press **TOUCH** (soft button 1) to play at the play point. Each press plays a particle near it;
   chains follow. Move the point with the POINT page (X, Y, Z, Radius).
4. For sound without touching: AUTO page, **Auto** on. Hypha plays phrases on the clock.
5. **STOP** (left arrow) silences everything and switches Auto off.

---

## The screen

```
 hypha : particle-network sampler @ ahabzutun                    (SSP title line)
+-------------------------------------------------------------------------------+
| MERGING                                                         STRETCH 2.4x |
| ORBIT                    ____________                               MIX 38%  |
|                      ___/  ___   ___ \___                                     |
|                     /  ___/  o\_/   \___ \        o  sounding point            |
|                    |  /   (O)--~-->o     |       (O) play point, ( radius     |
|                     \_\____  ____/  ___/         ~~> exchange                 |
| POINT 1/10                 \__/  \__/                                          |
| 128 PARTICLES - MYPACK          o o o o ...  PHRASE 3   6 VOICES - CLOCK INT  |
+-------------------------------------------------------------------------------+
 [ Point X ] [ Point Y ] [ Point Z ] [ Radius ]          [TOUCH][AUTO][HOLD][NEXT]
                                                         [FOLLOW]
```

**The cloud.** Every particle (one per fragment) adds a soft blob to a 3D field, and the
surface of all of them together is drawn as stacked contour lines, the way MYCEL does it. Where
particles are close the blobs melt into one body; where they drift apart it breaks into lumps.
A particle that swells while it sounds makes its part of the cloud bigger, and the contour
lines light up blue where sound is coming from. Lines at the back are hidden.

On top of the cloud:
- **sounding points**: the four particles sounding most, as small light points (only a rim
  when they are behind the cloud);
- **exchange**: a grey bow with a tip from the neighbour lending its sound to the one sounding
  (see Exch max);
- **the play point**: a ring with an arc showing its *Radius*. It flashes when you play.

The play point is also the **attractor**: particles within its radius are pulled towards it
(*Pull*, SPACE page), the round patterns turn around it, the *merging* state gathers the swarm
there, and *Follow* moves it with incoming audio.

**Status** in the corners: the swarm's state (*apart*, *merging*, *returning*; HOLD in Auto) and
pattern; top right what the voices do right now (mean stretch, mean exchange mix); bottom left
the page, particles and pack; bottom middle the phrase in Auto; bottom right voices and clock.

---

## Controls

Up / down change the parameter page; the four encoders change the four parameters shown.
Push an encoder while turning for fine steps.

The first five pages hold MYCEL's controls; the others are Hypha's extras.

| page  | encoder 1 | encoder 2   | encoder 3    | encoder 4    |
|-------|-----------|-------------|--------------|--------------|
| POINT | Point X   | Point Y     | Point Z      | Radius       |
| MODE  | Mode      | Explore     | Base         | Swell        |
| FIELD | Coupling  | Motion      | Rate         | Memory       |
| SOUND | Melt max  | Exch max    | Chop ms      | Rest         |
| TONE  | Pitch     | Output      | Pan          | Delay        |
| AUTO  | Auto      | Phrase bars | Hold         | Seed         |
| CLOCK | Clock     | MIDI clk    | Int BPM      | Sync         |
| CLOCK | Host sync |             |              |              |
| INPUT | Follow    | Gate dB     | Notes        | Velocity     |
| SPACE | Depth     | View        | Tilt         | Pull         |
| MORE  | Reach     | Likeness    | Grain ms     | Grain spread |

**POINT**: where you play.
- *Point X / Y / Z*: the play point across, down and into the cloud (0 = front, 1 = back).
- *Radius*: how far around the point a trigger may land, and how far the point pulls. Small =
  precise (always the same few sounds); large = a wide neighbourhood, picked by dice with closer
  particles more likely and resting ones skipped.

**MODE**: how a touch plays (the TOUCH button, the Touch input, MIDI notes).
- *Mode*:
  - **network**: a particle near the point plays, and the hit runs on through the links (Coupling,
    Delay): the connected field answers.
  - **point**: a particle near the point plays, nothing else. For picking sounds by place.
  - **ring**: each trigger plays the particle at the next spot round the point's Radius, an eighth
    of a turn on: eight triggers circle the area.
  - **path**: each trigger moves on to the fragment that sounds most like the last one (nearby
    ones first, never one of the last eight), so a steady trigger follows a route through
    similar sounds. Moving the point further than its Radius starts a new route there.
- *Explore*: how adventurous Auto is: 0 = each new phrase stays close to the one before and the
  swarm keeps to its Base pattern; 1 = always the phrase least like the recent ones, and the
  movement changes often.
- *Base*: the swarm's own movement, one of 24 patterns (rest, orbit, clusters, tide, breathe,
  lattice, swirl, scatter, ring, spiral, pendulum, lanes, split, pulse, snake, blob, shear,
  vortex, rain, planets, weave, mirror, tangle, columns). Changing it blends over 2 s. In Auto
  the swarm leaves it for spread-out patterns while *apart* and gathering ones while *merging*,
  and comes back to it while *returning*; top left shows the blend, e.g. SCATTER > BLOB.
- *Swell*: how much particles grow when they play (and so how far they melt, see Melt max).

**FIELD**: how the field moves and connects.
- *Coupling*: how much of a hit is passed on (network mode). Low: single notes. Around 0.8:
  short chains. Above 1: long, branching cascades (Hypha limits them, they always die out).
- *Motion*: 0 = particles stay at their home (placed by sound: brighter to the right, noisier
  lower down); 1 = they follow the pattern fully.
- *Rate*: speed of the pattern (0.15–3).
- *Memory*: links that carry hits are remembered: a remembered link is chosen more often (up to
  4×) and kept even when its particles drift a little apart, so the swarm grows favourite
  routes. 0 = it forgets within a second; 1 = routes fade over about a minute. Path mode
  remembers its routes too.

**SOUND**
- *Melt max*: how far a sounding fragment may melt. A particle swells while it sounds (Swell),
  and its swelling sets the melt: after the first 20 ms (the attack stays intact) the fragment
  turns into overlapping grains and lasts up to 8× longer. Melt max is the ceiling; the swarm's
  state moves the actual amount (more while *merging*).
- *Exch max*: exchange, MYCEL's blending. Every sounding fragment also reads its nearest
  neighbour (in 3D) at the same place and crossfades into it as the two come close: 0.28 apart
  nothing, 0.06 apart 85 % of Exch max. The mix follows the real distance while the sound plays,
  so a pattern that brings particles together melts their sounds into each other. The cloud
  shows it as grey bows; MIX top right shows how much is mixed right now.
- *Chop ms*: how much of each fragment is read (20 ms – 2 s of the recording; the end fades over
  5 ms). Short: clicks and grains of the start; 2 s: whole fragments. Melt stretches what is read.
- *Rest*: how long a particle stays quiet after it played (0.02–2 s). A resting particle stores
  what reaches it and fires once rested. Long Rest = sparser, more varied; short = busier.

**TONE**
- *Pitch*: −24 to +24 semitones (speed changes with it, like tape).
- *Output*: output level. *Pan*: on = position across the field sets the stereo position.
- *Delay*: how long hits take to travel along links (scaled by distance; 20 ms – 1 s).

**AUTO**: Hypha plays by itself.
- *Auto*: on = a 16-step phrase plays on the clock. Each step plays the particle nearest one of a
  few points in the field (skipping resting ones), and the chains do the rest.
- *Phrase bars*: how many bars a phrase repeats before Hypha picks a new one (1–16).
  Each new phrase is chosen to differ from the last eight.
- *Hold*: keep the current phrase (motion and chains go on). After releasing Hold the next
  phrase comes at the end of the current one's bars (at once if they have already passed while
  held); press **Next** to change right away.
- *Seed*: picks a different sequence of phrases. The same seed and pack replay the same sequence.

In Auto the swarm also breathes on its own: *apart* (sparse, particles at home) → *merging*
(denser, more melt and exchange, pulled together) → *returning* (thin, quiet, recovering) →
*apart*. Busy playing uses up energy and moves it on; quiet lets it recover.

**CLOCK**
- *Clock*: auto (Clock input if patched, else MIDI clock if running, else internal), internal,
  clock in, midi. With midi, the clock line shows the tempo measured from the pulses (or NO PULSES).
- *MIDI clk*: what one MIDI clock pulse is: standard 24 ppqn, or one 16th / 8th / quarter, for clocks
  that can't send 24 ppqn (Teletype's `I2M.CLK` sends one pulse per call: with 16ths, `M 88` is 170 BPM).
  8ths and quarters are split into 16ths. MIDI start resets.
- *Int BPM*: tempo of the internal clock.
- *Sync*: hits travelling along links arrive on the clock's 16ths.
- *Host sync*: the swarm moves with the tempo (Rate 1.00 = speed at 120 bpm).

**INPUT**
- *Follow*: with audio in Follow L (and R), every onset in that audio touches the swarm, and the
  attractor follows the audio: brightness moves it across, loudness up and down.
- *Gate dB*: Follow ignores the audio below this level (−60 to 0 dB, default −33).
- *Notes*: what incoming MIDI notes do (note input on in the MIDI settings). *play*: every note
  plays at the point, velocity = loudness. *pitch*: the same, transposed by the note (C4 = as
  recorded, C5 = an octave up); the chain it starts keeps that transposition.
- *Velocity*: how hard the TOUCH button plays (notes and gates bring their own).

**MORE**: *Reach* (links per particle, 2–6), *Likeness* (0 = links go to the nearest particles; higher
= to particles that also sound alike), *Grain ms* / *Grain spread* (grain length 20–120 ms and how
far each grain wanders).

**SPACE**: the swarm is three-dimensional, and depth is heard.
- *Depth*: how deep the swarm is. 0 = flat. Higher: particles spread front to back, links use the
  real 3D distance (so two particles on top of each other on screen can be far apart), and a
  particle further back sounds quieter and darker (at full Depth up to about half as loud, with
  the highs rolled off to ~1 kHz). Each fragment's home depth comes from its loudness: quiet
  fragments live at the back. Patterns move in depth too: the round ones tilt like a turning
  plate, breathe breathes front to back, the waves roll through, lattice gets a second layer
  with more than 64 fragments.
- *View*: turn the cloud around the vertical axis (−180° to 180°). *Tilt*: how far you look down
  onto it (0–60°). Only the picture turns; the sound stays the same.
- *Pull*: how strongly the play point gathers the particles within its radius (0 = not at all).

**Buttons**
- **TOUCH**: play at the point (the same as a gate in the Touch input). **AUTO**, **HOLD**,
  **FOLLOW**: on/off. **NEXT**: next phrase.
- MIDI learn on TOUCH: start learn, press the TOUCH button, send the CC.
- Left arrow: **STOP**. Right shift: **PACKS** / **LOAD** / **MAKE**. Left shift: **BACK**.

---

## How triggering works

**What starts a hit.** A *touch* plays one particle, always at full strength, even if it is
resting:
- **TOUCH (button), the Touch input, MIDI notes**: depends on *Mode*. In network and point
  mode a particle within *Radius* of the play point (in 3D), by dice: closer ones more likely,
  resting ones skipped (nothing inside: the one nearest the point). Only in network mode does
  the hit run on through the links. Ring and path: see MODE;
- **Follow**: every onset in the audio, at the spot the audio steers the attractor to;
- **Auto**: each step of the phrase, at its spot (nearest particle that is not resting).

**What a particle does when it plays.** It sounds its fragment (melted by Swell and Melt max, mixed with its neighbour by Exch max),
lights up, and rests for *Rest* seconds. Then it passes the hit on: one link, sometimes two
(more likely with high Coupling), picked by dice with closer links more likely. What travels is
the hit's strength × *Coupling*; it arrives after *Delay* × the length of the link (on the next 16th
with Sync).

**What a particle does when a hit arrives.** Awake: it plays at the strength that arrived
(quieter as the chain goes on) and passes it on again. Resting: it stores the hit and plays
once its rest is over, if enough was stored. A chain ends when the strength falls below 5 %,
after 12 links, or at the hit-rate limit (24 chain hits a second; touches do not count).

So: Coupling sets how far chains go, Delay how fast they travel, Reach and Likeness which way, Rest
how often the same particle can sound, and the pattern which particles are neighbours right now.

**Clock and Touch.** They are independent: a touch plays the moment it arrives, clock or not, and
the clock never plays anything by itself. The clock comes in at three places:
- **Auto**: the phrase steps on the clock's 16ths (the Clock input takes one trigger per 16th;
  MIDI clock is divided down from 24 per quarter). Without Auto, the clock does nothing audible.
- **Sync** (CLOCK page): the hits a touch sets off along the links land on the next 16th, so a
  free touch starts a chain that falls into time.
- **Host sync**: the swarm's movement speed follows the clock's tempo.
So: touch for playing by hand (or from a sequencer's gates), Auto for letting Hypha play on the
clock, Sync to put the chains of your touches on the grid.

---

## Inputs and outputs

| input | |
|---|---|
| Clock | 16th-note clock (trigger) |
| Reset | phrase back to step 1, travelling hits dropped |
| Touch | gate: plays at the point; the voltage sets velocity |
| Attract X, Attract Y | CV added to Point X / Y (±5 V = ±half the field) |
| Motion, Stretch, Borrow | CV added to Motion, Melt max, Exch max |
| Hold | gate: holds the phrase while high |
| Next | trigger: next phrase |
| Follow L, Follow R | audio for Follow |
| Stop | trigger: silence now. While high, nothing new sounds |
| Depth | CV added to Depth (+5 V = full) |
| Attract Z | CV added to Point Z (±5 V = ±half the depth) |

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

Hypha takes MIDI in three ways. Set them on Hypha's MIDI page (TheTechnobear's system menu).

**A setup that works well**
1. **MIDI in**: your controller or sequencer. Hypha remembers it by name and reconnects when
   USB devices come up in another order.
2. **Channel**: give Hypha its **own channel** (not "all"). On "all" every message meant for
   other modules reaches Hypha too.
3. **Note input on** if you want to play it from keys or a sequencer: every note plays at the
   point, velocity = loudness.
4. **Clock**: send MIDI clock and set Clock to *auto* or *midi* (24 clocks per quarter, Hypha
   steps on 16ths). A MIDI Start resets the phrase when transport input is on in the MIDI settings.
5. **MIDI learn** (CC → parameter) for continuous controls. The most playable: **Point X / Y /
   Z** (you steer through the cloud while the notes play), *Radius*, *Exch max*, *Melt max*,
   *Pull*, Motion, Coupling. Map a button to **Hold** or **Next** if you like.
6. **Playing in key**: *Notes* = *pitch*. Notes play at the point at the note's pitch, and their
   chains follow in that key.

**Avoid** mapping a moving CC (an LFO) to TOUCH: every message becomes a trigger. Map the LFO to
Point X / Y instead, and trigger with notes.

The SSP keeps MIDI mappings by parameter position. New parameters are only ever added at the end
of the list, so mappings stay where they are across updates.

---

## Packs

A pack is a folder in `/media/BOOT/hypha/packs/` with `audio.wav` (all fragments back to back),
`fragments.txt` (one line per fragment) and `pack.txt` (name and sources). Up to 128 fragments and
3 minutes of audio.

Coming from Schwarm: move `/media/BOOT/schwarm/packs` to `/media/BOOT/hypha/packs`. Patches that
still point at the old folder find their pack in the new one.

**Deleting a pack**: on the PACKS page, select it and push soft button 8 (DELETE) twice; the first
push only asks (SURE?), any other button keeps the pack. The folder is removed from the card. A
pack that is loaded stays in memory until you load another, but patches that use it will not find
it next time.

**On the module**: copy WAVs to `/media/BOOT/samples` (subfolders are fine). PACKS →
*+ new pack from samples*. Push an encoder to open a folder or pick a file (`*` = picked); push
encoder 2 to pick every WAV in the folder; encoder 4 sets the number of fragments (128, as in
MYCEL, unless you turn it down; they are shared out by file length). Right shift
**MAKE**: the pack is written (named after the folder) and loaded. Up to 32 files, the first 5
minutes of each.

**On a computer**:
```
python3 tools/hypha-pack.py packs/mine a.wav b.wav --fragments 128 --name "mine"
scripts/deploy-packs.sh <ssp-host> packs
```

Material with clear attacks chops cleanly; long smooth sounds are cut evenly. Mixing a few
contrasting sources (a loop, a pad, a voice) gives the most interesting swarms.

---

## CPU meter

The title line shows this module's own CPU load on the right: *CPU 3.2%* is the average over the
last second, *peak 9%* the slowest single audio block of the last two seconds (orange from 50%, red
from 80%), and *CPU idle* when the module gets no audio (not patched). 100% would mean a block took
as long as the audio it made. The SSP's own meter shows the whole patch block by block, so it jumps;
these numbers are for this module alone, and steadier.

## When something seems wrong

- **"not running – patch Mix L / Mix R"**: the SSP does not run unpatched modules.
- **It plays although nothing is touching it**: Auto is on, or something is coming in: the Touch or
  Follow input, MIDI notes, a MIDI mapping on TOUCH.
- **The same sample over and over**: with a very short Rest every particle is awake again at once,
  so TOUCH keeps finding the same one; lengthen Rest a little. Or the radius holds only one or two
  particles: make Radius bigger (POINT page).
- **Hold seems to do nothing**: Hold keeps the phrase; the change only shows at the end of the
  phrase. Press Next.

**Diagnostics** (from a shell on the SSP):
```
touch /tmp/hypha-debug   # every 2 s: /tmp/hypha-state.txt (settings, inputs, MIDI, hits)
touch /tmp/hypha-rec     # the next 10 s of Mix L/R in /tmp/hypha-rec.wav
```
`rm /tmp/hypha-debug` stops the state file.

---

## Building

```
core/      engine (plain C++17, no JUCE): Pack, PackMaker, Engine
desktop/   schwarm-tests, schwarm-render, schwarm-make, schwarm-bench, schwarm-prof, schwarm-equiv
ssp/       the SSP plugin (TheTechnobear's framework)
tools/     hypha-pack.py
scripts/   build-ssp.sh, deploy.sh, deploy-packs.sh, test.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

It uses `../surge` from this repository (Surge's core provides the dice and the WAV reader), and a
checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) next to the repository
(`../SSP-technobear`); `KETTE_ROOT` and `TB_SSP_ROOT` override both.

```
scripts/test.sh                  # engine tests
scripts/test.sh packs/mine       # + 30 s renders of auto and touch mode
scripts/build-ssp.sh             # -> build-ssp/hypha.so
scripts/deploy.sh <ssp-host>       # -> /media/BOOT/plugins/hypha.so, then restart the SSP
```

**Performance work** happens on the SSP itself: cross-build the desktop tools
(`cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake`), copy
them over and run them there. `schwarm-bench <pack>` gives the load and slowest block of four
settings; `schwarm-prof <pack> [default|stretched|worst]` splits the time into the engine's parts and
blocks with / without a control tick; `schwarm-equiv <pack> <prefix>` renders seven fixed scenes to
raw files, so two builds can be compared bit for bit (`md5sum`). What the December 2026 overhaul
changed and why (the Cortex-A17's pipeline stalls, memory, prefetching) is in the comments at the
top of `core/src/Engine.cpp` and next to each change.
