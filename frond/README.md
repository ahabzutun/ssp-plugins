# Frond

A fractal percussion machine for the Percussa SSP.

A kick and a snare play the floor of the groove. Every hit of theirs can grow a **burst**: the time
after the hit is split into two, three or five parts, each part is kept by chance and split again,
down to six levels, like the fronds of a fern. Every kept part is a small percussive hit, quieter,
higher and shorter the deeper it sits, with its own microtiming, its own effects (crush, decimate,
drive, filter) and its own place in a room around four speakers. Run, speed, gate and mutate are
one press away, so Frond is made to be played live.

**Frond 2** makes it generative rather than sequenced: the kick and snare bar can **grow** (each bar
rewritten from the last, off the grid in places) or come in **clusters** with silences between;
bursts can be **gestures** (bounce, stutter, scatter, rush, fall) as well as trees, **cascade**
(burst hits seed new bursts, paid from an energy pool, so activity swells and dies down), and
**inherit** their sound down a lineage; and the whole thing can **evolve** by itself over minutes in
phrases, until you **lock** it. The main view is five pages of macros; every single setting is in
SETUP. With the new settings at their defaults Frond plays as Frond 1 did, so old patches sound the
same.

---

## About

Frond is an original design for this repository, not a port: the kick and snare layer is a pair of
Euclidean patterns with chance, the burst layer a recursive subdivision with seeded dice, and the
built-in sources are small synths named after the mathematics in them (Weierstrass partials, the
logistic map, the Cantor set, a wavefolder). Kits are folders of WAVs in Surge's format, and the kit
maker is Surge's. Every random decision comes from seeds, so anything you like can be locked and
recalled.

---

## Quick start

1. Add Frond to a slot and **patch Mix FL and Mix FR** to outputs (or all four Mix outputs for
   quad). The SSP only runs modules that are patched; until then the screen says *not running*.
2. Press **RUN** (soft button 1). Kick and snare play at 120 BPM, bursts grow from them.
3. GROUND page: **Theme** picks the starting groove (*clusters* for no beat at all), **Wander** up
   lets the bar grow away from it, **Density** makes the floor sparser or busier.
4. CANOPY page: **Bloom** for bigger bursts, **Contagion** for bursts that set off bursts,
   **Mutate genes** for lineages that change their sound as they spread, **Rust** for dirt.
5. WEATHER page: **Weather** up and Frond changes by itself, in phrases of **Season** bars. SEED
   page: **Lock** freezes whatever you like.
6. Press **MUTATE** for new seeds, **UNDO** to go back, **FILL** for a big cascade now.
7. Right shift **KITS** to load a kit (or keep the built-in synths); right arrow **SOUND** to
   change the eight sounds. **STOP** (left arrow) stops and silences everything.
8. Clocked or played from Teletype, Orca or a sequencer? See
   [Playing it from outside](#playing-it-from-outside-teletype-orca).

Every macro sits at 0.5 by default, which leaves the SETUP settings as they are: down calms them,
up runs them wild. So SETUP sets the centre, the macro sweeps around it.

For quad: patch Mix FL / FR / RL / RR to four speakers and leave *Output* (SETUP TRANSPORT) on *quad*. For
headphones or a stereo mixer set it to *stereo*: the rear is folded into the front.

---

## Grown, cascading, evolving

**The floor.** *Form* (SETUP CLUSTERS, or Theme *clusters*) decides what kick and snare are:

- **grid**: the theme (Euclidean kick and snare, SETUP KICK / SNARE, or a *Theme*) rewritten every
  bar by *Growth* rules: a cell splits into 2, 3 or 5, cells merge, kick and snare swap, a hit is
  pushed off the grid, a beat echoes another, hits are added or dropped. *Gravity* pulls the bar
  back toward the theme (high: it stays close; low: it remembers up to 32 bars and strays far),
  *Off-grid* allows the triplets, fives and pushed hits, *Density* tips add against drop. Growth 0 =
  the theme every bar (Frond 1). Anchors still hold when they are on.
- **clusters**: no beat skeleton: clumps of hits (*Clump*: scattered singles .. big tight clumps
  with long silences), *Cluster hits* per bar on average, *Kick share* of them kicks. Only a clump's
  first hit grows a burst, so the bursts stay apart.

**Bursts** (*Shape*, SETUP SHAPE): the **tree** described below, or a **gesture**, one sound and
colour per burst with its hits at least 30 ms apart: **bounce** (speeds up, like a dropped ball),
**stutter**, **scatter**, **rush**, **fall** (slows down), or **mixed** (each burst rolls one).

**Cascades** (SETUP CASCADE): a burst hit seeds a smaller, quieter burst with the chance *Cascade*
x its velocity; that one can seed another, up to *Generations* bursts per lineage. They are paid
from an energy **pool** (*Energy*: 8 .. 128 hits) that refills by *Refill* per bar, so activity
builds, saturates and thins out again by itself. **FILL** (button, input, note) fills the pool and
cascades hard for a bar.

**Genes** (SETUP GENES): a branch hands its voice, pitch and effect colour (and a gesture its
shape) to its children; each child changes one of them with the chance *Mutation*. At 0 a whole
lineage keeps one sound; at 1 every tree hit rolls its own, as in Frond 1.

**Evolve** (SETUP EVOLVE, the Weather macro): slow random walks around your knobs (growth, branch,
depth, span, cascade, the effects, spread, density, off-grid, clusters), each with its own period of
8 to 64 bars (*Drift rate* speeds them up), and **phrases** of *Season* bars, each with its own arc:
a build to a peak, often a **breakdown** (kick and snare thin out, sometimes the kick drops out
entirely, bursts get long and sparse) and a **fill** on the last bar. *Arc* sets how deep it goes.

**Dynamics** (SETUP DYNAMICS, the Dynamics macro on KIT): *Accent* gives kick and snare an
accent motif, new every two bars, over the metre (the bar's first beat strongest, off-beats and
off-grid hits softer), a crescendo through a fill and softer breakdowns. *Ghosts* adds soft snares
on the off-16ths (grid and grown forms). *Contour* gives each burst a velocity shape: it swells,
fades, peaks in the middle, ends on an accent or comes in waves. *Vel tone* makes velocity more
than loudness: a hard hit is brighter, a bit longer and a touch higher, a soft one darker and
quieter, also for hits from notes and trigger inputs.

**The kit** (KIT page, SOUND): every slot has a tone filter (*cutoff*, *reso*, low / band / high,
on every hit it plays, before the effects); *Tune* and *Tone* move the whole kit's pitch and
brightness; *Kit drift* lets each slot wander slowly in pitch (±3 semitones) and brightness (±1.5
octaves) on the evolve clock, and gives each lineage a tone of its own that its children inherit
and mutate.

**Lock** loops the last 1, 2, 4 or 8 bars exactly, evolution included: the evolve clock stands
still and the loop's bars replay as they were. Unlocking carries on from there. Everything is
seeded: the same seeds grow the same bars.

## How a burst grows

```
 kick ─┬───────────────────────────────┬─────────────── span (1/4 note) ───────────┐
       │                               │                                          │
 1     ●───────────────────────────────●──────────────────────────                (split 2: both kept)
 2     ●─────────●─────────●           ●──────────●                               (split 3: some kept)
 3     ●───●     ●───●───●             ●───●───●  ●───●                           ...
```

- A burst starts at a **root**: by default every kick and snare hit (*Spawn from* = kick+snare), so
  the bursts answer the base. It can also start on the grid, from the gate, or from SPAWN.
- The root owns a **span** of time (1/32 note to one bar). The span is **split** into 2, 3 or 5
  equal parts (*mixed*: 2 or 3, rolled per part); each part is kept with the chance **Branch** and
  split again, down to **Depth** levels. Every kept part is a hit (*Leaves only*: just the deepest).
- One level down: velocity × **Decay**, pitch + **Ratio** semitones, a ±**Pitch spread** roll,
  shorter decay, more **Jitter** (ms, early or late), every second part pushed late by **Swing**.
- **Lean** squeezes the parts toward the start of their parent (positive: a rush, like a bouncing
  ball) or toward its end (negative: a drag).
- Guards: at most 128 hits per burst, at most 16 burst voices at once (the oldest is cut), and
  hits below 5 % velocity are dropped, so no setting runs away.

Which sound a hit plays: **Voice map** *by level* (level 1 → slot 3, level 2 → slot 4, … level 6 →
slot 8), *scatter* (rolled per hit), or *one* (all on *One slot*).

---

## The screen

```
 frond : fractal percussion machine @ ahabzutun                      (SSP title line)
+-------------------------------------------------------------------------------------+
|  6 ·        ·  ·                    |                   RUN             4.11        |
|  5 ·   ·  ··· ··                    |                   x1.0   GATE   BURSTS        |
|  4 ··· ·  ·····  ·     ·            |                   lock off  seed 1  undo 0    |
|  3  ·· ·   ····     ·  ··           |                   INT 120.0 BPM   voices 16   |
|  2 ·    · ·  ·  ·      ·            |                   kit frond-printed  +------+ |
|  1  ·       ·        ·              |                                      |FL  FR| |
|  ──┼───────┼───────┼───────┼────────|─ base line                          |  \·  | |
|  K ■       ■       ■       ■        |                                      |RL  RR| |
|  S         ■               ■        |                                      +------+ |
| GROUND 1/5          ● clean ● filter ● crush ● decim ● drive                        |
+-------------------------------------------------------------------------------------+
 [ Theme ] [ Density ] [ Wander ] [ Sway ]          [RUN][GATE][SPAWN][KICK]
                                                    [SNARE][MUTATE][UNDO][FILL]
```

**Bar view** (left): one bar, left to right, with the playhead (orange) sweeping over it. The bar
that just played stays and fades as the playhead comes round again.
- **K / S lanes** under the base line: kick and snare hits, wider = louder.
- **Bursts** grow as one **mycelium** from the base cord: every hit is a glowing node, joined to
  the part it grew from by a hypha that is thick near the cord and thins as it climbs. A cascade
  grows on from the hit that seeded it, so a busy lineage climbs into a fine canopy at the top; its
  hyphae take the generation's colour (green the first burst, then teal, pink, yellow). Nearby
  nodes of the same voice are cross-linked by faint threads, as hyphae fuse. A node's colour is
  the effect it rolled (green clean, blue filter, orange crush, purple decimate, red drive), bigger
  = louder; a white ring means it also went to the Throw send.

**Status** (top right): RUN / STOP (or WAIT: locked to a clock, waiting for its bar line),
bar.step, speed (as a note value), gate and bursts on/off, lock, seed, undo steps, the clock and its
tempo (LOCK while following an outside clock), sounding burst voices, the loaded kit.

**Frond 2 on the bar view**: under the K / S lanes, the **grown bar's cells**: a tick per cell (taller = bigger cell), a mark where one plays (white kick, green snare,
dim ghost). Under the status, the **phrase**: a box per bar, the current one lit (green, purple in a
breakdown, orange on the fill), the bar below it the phrase's intensity, and its name (PEAK, BREAK,
FILL).

**Animation**: the GPU moves the picture at the screen's frame rate. A hypha grows out to its
node just before the hit sounds, with a bright growing tip, and a pulse of light runs along it
once it lands; the node pops in with a white-hot flash and settles to its effect colour; its glow
flares and fades; glows add up like light, so busy clusters shine; every edge is soft
(anti-aliased); the playhead sweeps on smoothly. The room view grows its threads the same way.
Without the GPU (or with `/tmp/frond-nogl`) the same picture is painted in software, without
animation.

**Room** (bottom right): the room from above, front at the top. Every burst hit flashes where it
sounded, on a thread out from the middle, and fades over about a second; the line shows the room's
rotation.

---

## Controls

Up / down change the parameter page; the four encoders change the four parameters shown. Push an
encoder while turning for fine steps. The main view holds what you play with; what you set once
lives in **SETUP** (left shift), the eight sounds in **SOUND** (right arrow).

| page    | encoder 1 | encoder 2    | encoder 3     | encoder 4 |
|---------|-----------|--------------|---------------|-----------|
| GROUND  | Theme     | Density      | Wander        | Sway      |
| CANOPY  | Bloom     | Contagion    | Mutate genes  | Rust      |
| WEATHER | Weather   | Season       | Room          | Level     |
| KIT     | Dynamics  | Tune st      | Tone          | Kit drift |
| PLAY    | Speed     | Fine         | Gate mode     | BPM       |
| SEED    | Seed      | Base seed    | Mutate amount | Lock      |

The macros (0.5 = the SETUP settings as they are; 0 = the calm end, 1 = the wild end):

| macro | moves | calm .. wild |
|---|---|---|
| Theme | kick and snare, form: *custom* (SETUP KICK / SNARE), four, two-step, broken, half time, sparse, clusters | picks one |
| Density | kick and snare chance, grow density, cluster hits | a sparse floor .. a busy one |
| Wander | Growth up, Gravity down, Off-grid up | the theme every bar .. a groove that strays far, off the grid |
| Sway | swing, drift, burst swing, level drag, jitter | straight .. loose and laid back |
| Bloom | Branch, Depth, Span | single taps .. deep, long bursts |
| Contagion | Cascade, Energy, Refill, Generations | bursts stay put .. bursts that spread and swell |
| Mutate genes | Mutation, Pitch spread, Ratio | a lineage keeps its sound .. turns into others |
| Rust | every effect amount and chance, the throw | clean .. broken |
| Weather | Evolve, Drift rate, Arc | still .. changing by itself, in phrases |
| Season | the phrase: 4, 8, 16 or 32 bars | (a setting, not a macro) |
| Room | Spread, Distance, rotation | narrow and still .. wide and turning |
| Dynamics | Accent, Ghosts, Contour, Vel tone, kick and snare vel range | every hit alike .. very dynamic |
| Tune, Tone, Kit drift | the whole kit's pitch (±12 st) and brightness (±3 octaves); slots wandering | (settings, not macros) |

**SETUP** (left shift; left shift again for BACK), with a short explanation of each page on screen:

| page      | encoder 1      | encoder 2       | encoder 3      | encoder 4     |
|-----------|----------------|-----------------|----------------|---------------|
| CLOCK     | Mode           | Clock           | MIDI clk       | Clock in      |
| TRANSPORT | Stop at        | Choke           | Speed acts on  | Output        |
| KICK      | Kick hits      | Kick rotate     | Kick chance    | Kick length   |
| SNARE     | Snare hits     | Snare rotate    | Snare chance   | Snare length  |
| BASE FEEL | Kick vel range | Snare vel range | Kick anchor    | Snare anchor  |
| GROW      | Growth         | Gravity         | Off-grid       | Grow density  |
| CLUSTERS  | Form           | Cluster hits    | Clump          | Kick share    |
| SWING     | Swing          | Kick drift ms   | Snare drift ms | Flam ms       |
| BURST     | Spawn from     | Span            | Split          | Depth         |
| SHAPE     | Shape          | Branch          | Decay          | Lean          |
| TIME      | Jitter ms      | Level drag ms   | Burst swing    | Snap          |
| VOICES    | Voice map      | One slot        | Leaves only    | Snap grid     |
| CASCADE   | Cascade        | Energy          | Refill         | Generations   |
| GENES     | Mutation       | Ratio st        | Pitch spread   | Depth link    |
| FX        | Crush          | Decimate        | Drive          | Filter        |
| FX %      | Crush %        | Decimate %      | Drive %        | Filter %      |
| FX MORE   | Throw %        | Base drive      | Base crush     | Burst level   |
| ROOM      | Spread         | Distance        | Rotate bars    | Room angle    |
| ROOM MORE | Rotate         | Rotate Hz       | Base spread    | Root angle    |
| EVOLVE    | Evolve         | Drift rate      | Season         | Arc           |
| DYNAMICS  | Accent         | Ghosts          | Contour        | Vel tone      |
| NOTES     | Notes          | Pitched         | Root           | Ctl notes     |
| NOTE MAP  | Kick note      | Snare note      | Burst note     | Fixed CC      |

**SOUND** (right arrow): the eight slots as one table: source, pitch, decay, ctrl, level, cutoff,
reso, filter type and the kit's sample. Encoder 1 picks the slot; encoders 2–4 edit the lit
columns: *source, pitch, decay*; down: *ctrl, level*; down again: *cutoff, reso, filter*; up goes
back. Push encoder 1, or soft buttons 1–8, to play a
slot on its own.

**Soft buttons** (main view): RUN (toggle), GATE (held), SPAWN (a burst now), KICK, SNARE (fire
them now), MUTATE, UNDO, FILL (a big cascade now). **Left arrow**: STOP. **Right arrow**: SOUND. **Right shift**: KITS.
**Left shift**: SETUP. Both shifts together: the SSP's system (MIDI) screen.

### Kick and snare (SETUP KICK, SNARE, BASE FEEL, SWING)

- *Hits*: a Euclidean pattern over the drum's *length* steps; *Rotate* shifts it. 0 hits = it only
  fires from its input, note and button.
- *Length* (1–32, default 16): each drum's own cycle. Kick 16 against snare 12, or a kick of 3 or 5,
  gives polymeters that drift against the bar and meet again; with *Lock* on they repeat too.
- *Chance*: how many of the pattern's hits play: the main "more or less frequent" control (CC 26
  sets both).
- *Swing* (GROOVE): every second 16th of kick and snare comes late, up to 0.6 of a step (0.33 ≈
  triplet swing). Grid-spawned bursts swing with them.
- *Drift ms*: each hit lands up to this far early or late.
- *Anchor* (SETUP FEEL): the kick on the first step of its cycle and the snare on its second and
  fourth quarter (steps 5 and 13 of 16) always play, whatever the chance. *Vel range*: how far a
  hit's velocity may fall below full.

### Bursts (SETUP BURST, SHAPE, GENES, VOICES)

- *Spawn from*: **kick+snare** (default), **kick**, **snare**, **grid** (a root every span, from the
  bar line), **gate** (only from the gate in *spawn* mode, SPAWN, the Spawn input and the burst note).
- *Span*: 1/32, 1/16T, 1/16, 1/8T, 1/8, 3/16, 1/4T, 1/4, 3/8, 1/2, 1 bar or 2 bars. *Split*, *Depth*,
  *Branch*, *Decay*, *Lean*, *Jitter*, *Ratio*, *Pitch spread*: see
  [How a burst grows](#how-a-burst-grows).
- *Burst level*: the bursts against the kick and snare. *Level*: the Mix outputs.
- SETUP VOICES: *Voice map*, *One slot*, *Leaves only*, *Depth link* (see Effects).

### Microtiming (SETUP SWING, TIME)

Applied to every burst hit, in this order:

1. its place in the tree (*Lean*), every second part late by *Burst swing*;
2. ± *Jitter* ms at random, more at deeper levels;
3. *Flam ms*: the whole burst earlier (−) or later (+) than the kick or snare that started it;
4. *Level drag ms*: each level a fixed amount later (+, laid back) or earlier (−, pushing) than
   the one above, so level 4 sits four times as far off as level 1;
5. *Snap* toward the *Snap grid* (1/32, 1/64, 1/16T, 1/32T): 0 = as it falls, 1 = quantised, in
   between = pulled part of the way. A hit whose grid point has already passed goes to the next one.

So *Jitter* and *Drag* loosen, *Snap* tightens: a high Snap with some Jitter gives hits that land on
the grid but pick different grid points each time.

### Effects (SETUP FX, FX %, FX MORE)

Every burst hit rolls its own effects: each one with its *%* chance, at half to full its amount.
The filter also rolls its type (low-, band- or high-pass) and cutoff. Order: filter → drive →
crush → decimate. Effects never change *which* hits play, only how they sound.

- *Crush*: bit depth, down to 2 bits. *Decimate*: sample rate, down to about 1 kHz. *Drive*: soft
  clip with up to 16× gain. *Filter*: resonance (the cutoff is rolled per hit).
- *Depth link* (SETUP VOICES): 0 = every level gets the same; 1 = level 1 gets little and the
  deepest the full amount.
- *Throw %* (SETUP FX MORE): chance a hit also goes to the Throw outputs (for the SSP's reverb or
  delay).
- *Base drive*, *Base crush* (SETUP FX MORE): on kick and snare in the Mix outputs. Their own Kick /
  Snare outputs stay clean.

### Room (SETUP ROOM, ROOM MORE)

- *Spread*: how far the parts of a burst fan out around their parent (up to ±90° at level 1,
  narrower each level down), so a burst grows across the room like a frond.
- *Distance*: positive = deeper levels move out to the walls; negative = inward; 0 = all halfway.
- *Rotate bars*: one turn of the room every so many bars. *Room angle* adds a fixed turn on top: map
  a controller's tilt to it (CC 27) to steer the room by hand.
- SETUP: *Root angle* (**kick front**: bursts from the kick start at the front, from the snare at
  the back; or **random**), *Rotate* (**sync** to bars or **free** at *Rotate Hz*), *Base spread*
  (pushes the snare toward the back; the kick stays in the middle).

### Playing (PLAY, SETUP CLOCK, TRANSPORT)

- *Speed*: the note value of one step: **1/4, 1/8., 1/8, 1/16., 1/8T, 1/16** (normal), **1/16T, 1/32,
  1/32T, 1/64**, i.e. ×1/4 … ×4 with dotted and triplet values. *Fine* ±50 % on top. CC 20 sweeps
  through them.
- *Gate mode* (the GATE button, the Gate input and the gate note, any of them):
  - **hold**: bursts only sound while the gate is high;
  - **toggle**: each gate switches the bursts on or off (default; they start on);
  - **spawn**: each gate starts a burst right now;
  - **duck**: kick and snare are silent while the gate is high (their bursts still grow).
- *BPM*: the tempo when nothing else clocks Frond (and always with *Clock* **own bpm**).
- SETUP PLAY: *Mode*, *Clock*, *MIDI clk*, *Clock in*: see
  [Playing it: clock, mode, notes](#playing-it-clock-mode-notes).
- SETUP TRANSPORT: *Stop at* (a RUN off takes effect **now**, at the next **beat** or **bar**;
  STOP is always now), *Choke* (cut sounding bursts when they switch off), *Speed acts on* (**both**
  layers, or only the **bursts** while kick and snare keep time), *Output* (**quad** or **stereo**:
  rear folded into front on Mix and Fractal).

### Seeds, lock, mutate (SEED)

- *Seed* picks the bursts, *Base seed* the kick and snare: mutate one without touching the other.
- *Lock* (1, 2, 4, 8 bars): the loop repeats exactly, effects and noise included. Off: every bar
  is new. (The room keeps turning over *Rotate bars*; set it to the lock length if the room should
  repeat too. Triggers from inputs and notes add on top of a locked loop.)
- **MUTATE**: a new seed (and, while the grown rhythm, clusters or Evolve play, a new base seed
  too), and with *Mutate amount* above 0 Split, Depth, Branch, Lean, Ratio and the four FX chances
  are nudged by up to ± that amount. **UNDO** steps back through the last 8
  mutations; the list is saved with the preset.

### Slots (SOUND)

Slot 1 is the kick, slot 2 the snare, slots 3–8 the burst sources. *Source*:

| source | sound | *ctrl* |
|---|---|---|
| Sample | the kit's WAV in this slot (none: the slot's synth) | – |
| Kick | sine with a pitch sweep and a click | sweep depth |
| Snare | two tones and noise | tone (0) … noise (1) |
| Weier | Weierstrass-style click: up to 8 partials at f·λᵏ, amplitude aᵏ; metallic | roughness (λ, a) |
| Chaos | logistic-map oscillator x ← r·x·(1−x) | r: pitched tick (0) … noise (1) |
| Cantor | noise gated by a Cantor set (middle thirds cut, recursively) | depth 1–5 |
| Fold | sine burst through a wavefolder | fold amount |

*Pitch* in semitones (±24), *decay* in seconds (deeper levels get shorter), *level*. *Cutoff*
(0 = 30 Hz .. 1 = 18 kHz; 1 with *low* = open, no filter), *reso* and the *filter* type (low-,
band-, high-pass): the slot's tone filter, on every hit.

---

## Inputs and outputs

| input | |
|---|---|
| Clock | clock pulses (*Clock in*: 24 ppqn, or one per 1/32, 1/16, 1/8, 1/4) |
| Reset | back to bar 1, step 1 |
| Run | gate: runs while high, stops when low |
| Gate | gate, see *Gate mode* |
| Spawn | trigger: a burst now (voltage = velocity; not in *Mode* sequencer) |
| Kick, Snare | trigger: fire it now (voltage = velocity; their bursts grow too; not in *Mode* sequencer) |
| Speed CV | 1 V per speed step |
| Branch CV | added to Branch (+5 V = full) |
| Depth CV | 1 V per level |
| Rotate CV | turns the room (5 V = one turn) |
| Mutate | trigger: MUTATE |
| FX CV | scales every effect amount (+5 V doubles, −5 V off) |
| Wander CV, Bloom CV, Contagion CV, Weather CV | added to that macro (+5 V = the whole way up, −5 V down) |
| Fill | trigger: FILL (voltage = velocity) |
| Lock | gate: locked while high (the Lock setting's length, 2 bars when it is off) |

| output | |
|---|---|
| Mix FL, FR, RL, RR | everything, in the room (stereo mode: FL / FR) |
| Kick, Snare | dry, mono, before base drive / crush |
| Frac FL, FR, RL, RR | the bursts only, in the room |
| Throw L, Throw R | the hits that rolled a throw, for a reverb or delay |
| Trig kick, Trig snare, Trig frac | 5 ms triggers on every hit |
| Activity | how busy the bursts are, 0–5 V, falling over 0.3 s |

Trig frac and Activity are good for driving other modules from the bursts: Activity into a
filter's cutoff or a VCA, Trig frac into an envelope or a sampler.

The Kick and Snare outputs also work well with TheTechnobear's VECT and ORBT, to move kick or snare
around the room as well: Frond places the bursts itself, hit by hit, which a panner after the fact
cannot do.

---

## Playing it: clock, mode, notes

Frond's clock, transport, notes and trigger inputs work like every drum module in this repository
(they come from `common/drumio`, see its README). SETUP PLAY and NOTES:

**Mode**: what plays.

- **sequencer**: only Frond's own kick and snare (and their bursts). Notes, the Kick / Snare /
  Spawn inputs and the KICK / SNARE / SPAWN buttons are ignored (control notes still work).
- **triggers**: Frond's own kick and snare rest; only what comes in plays: notes, the inputs, the
  buttons. Bursts still answer every hit. Good for playing it from a controller or Teletype.
- **both** (default): the two layered.

Outside hits play the moment they arrive, never quantised.

**Clock**: who sets the time.

- **auto** (default): the Clock input if it is patched, else MIDI clock if it ticked in the last
  0.6 s, else *BPM*.
- **own bpm**: Frond runs on *BPM* and ignores the Clock input and MIDI clock (MIDI start / stop
  still start and stop it).
- **midi**, **clock in**: follow that clock.

With an outside clock Frond is locked to it pulse by pulse: it measures the tempo from the pulses,
never runs more than one pulse ahead, catches up when it falls behind, and **stops when the clock
stops** (and goes on when it comes back). RUN waits for the clock's next bar line (the status says
**WAIT**); a MIDI start starts it on the first tick.

*MIDI clk* and *Clock in* say what one pulse is worth: **24 ppqn** (standard MIDI clock, the MIDI
default) or one pulse per **1/32, 1/16** (the Clock input default), **1/8** or **1/4**. Teletype's
`I2M.CLK` sends one MIDI clock message per call: set *MIDI clk* to the value you call it at.
*Speed* works on top of the clock: at 1/32 Frond plays two steps per clock 16th and stays locked.

**Notes** (SETUP NOTES; Frond reads them itself, the SSP's *note input* can stay off; velocity counts):

- **drum map** (default): *Kick note* 36, *Snare note* 38, *Burst note* 39 (a burst now), set on
  SETUP NOTE MAP.
- **pitched**: every note plays the *Pitched* voice (kick, snare or burst), retuned from its slot's
  pitch; *Root* (default 60, C4) plays it as it is, a note up a semitone higher and so on.

**Control notes** start at *Ctl notes* (default C1 = 24; *off* = none) and work in every mode:

| note | |
|---|---|
| 24 | RUN on / off |
| 25 | reset to bar 1 |
| 26 | gate, held as long as the note |
| 27 | MUTATE |
| 28 | UNDO |
| 29 | FILL |
| 30 | Lock, held as long as the note |

The Run input is a gate (runs while high), the Reset input a trigger; the Gate, Mutate, Fill and
Lock inputs are the same as those notes.

### Playing it from outside (Teletype, Orca)

Frond does not need its own sequencer. In **triggers** mode its kick and snare rest and only what
comes in plays; **both** layers the two. Either way every outside hit grows bursts, cascades and
genes as Frond's own hits do, and the pool and Evolve keep going in time even while the transport
is stopped, so a module played only by triggers still swells, thins out and evolves.

- **Teletype**: triggers into Kick, Snare and Spawn (the voltage is the velocity), Fill for a big
  cascade, a gate into Lock to freeze the evolution while it is high, CV from `CV 1..4` into Wander,
  Bloom, Contagion and Weather to steer it. Clock it through the Clock input or `I2M.CLK` (set
  *Clock in* / *MIDI clk* to what you send), or leave it on its own BPM.
- **Orca** (MIDI): notes 36 / 38 / 39 for kick / snare / burst (or *pitched* notes on one voice),
  the control notes from 24 (run, reset, gate, mutate, undo, fill, lock), CC 28–31 for the four
  macros, MIDI clock if you want it to follow.

---

## MIDI

Set MIDI in on Frond's MIDI page (TheTechnobear's system menu). Frond remembers the device by name
and reconnects when USB devices come up in another order. Give Frond its **own channel**. Notes:
see [above](#playing-it-clock-mode-notes).

**CCs** (with *Fixed CC* on, SETUP NOTE MAP):

| CC | |
|---|---|
| 20 | Speed (1/4 … 1/64) |
| 21 | Fine |
| 22 | Branch |
| 23 | Depth |
| 24 | Crush amount |
| 25 | Drive amount |
| 26 | Kick and snare chance |
| 27 | Room angle (a controller's tilt) |
| 28 | Wander |
| 29 | Bloom |
| 30 | Contagion |
| 31 | Weather |

**MIDI learn** (the SSP's system screen, CCs only) works on every parameter, the triggers included:
KICK, SNARE, SPAWN, MUTATE and UNDO fire when a learned CC rises from 0, with the CC's value as the
velocity, however soft; GATE is high while the CC is above 0; RUN is on while the CC is above 63. If a learned CC
is one of 20–31, turn *Fixed CC* off so the two don't fight. The SSP keeps MIDI mappings by
parameter position: the new clock, mode and note settings took the places of the old ones (*Sync*
became *Mode*), and new parameters are only ever added at the end.

**From older patches**: *Clock* starts on **auto** (the old *Clock* / *Sync* settings are gone), the
kick / snare notes, *MIDI clk*, *Clock in* and BPM carry over. The control notes moved from 40–44
to 24–28 (*Ctl notes*), and the Run input is now a gate instead of a toggle.

**From Frond 1 patches**: they sound the same (Growth, Cascade and Evolve open at 0, Mutation at 1,
the macros at 0.5). The settings that were on the twelve main pages are now in SETUP, with the same
values and MIDI mappings; the main view shows the macros. The new parameters, inputs, control
notes (29, 30) and CCs (28–31) are all added at the end.

---

## Kits

A kit is a folder in `/media/BOOT/frond/kits/` with up to eight WAVs. A file whose name starts with
1–8 goes to that slot (`1-kick.wav`, `2-snare.wav`, `3-…`); any rate, mono or stereo (mixed down),
up to 10 s each. Slots without a file use their synth.

**KITS** (right shift) lists the built-in synths, the two makers, your kits and Surge's kits.
- Push an encoder (or right shift **LOAD**) to load. Slots with a sample switch to *Source*
  Sample, slots without one back to their synth. Loading a preset restores its kit without
  touching the sources saved with it.
- **Surge kits** (from `/media/BOOT/surge/kits`) are imported: copied into Frond's folder with kick
  and snare in slots 1 and 2 and the rest in Surge's order (rim, clap, perc, tom, hat, open hat),
  then loaded. Surge's folder is not touched.
- Soft buttons 1–8 play each slot of the loaded kit on its own.

**Making a kit on the module**: copy WAVs to `/media/BOOT/samples` (subfolders are fine). In KITS
pick a maker; push an encoder to open a folder or pick a file (`*` = picked), push encoder 2 to
pick a whole folder; right shift **MAKE**. Up to 32 files.
- **+ new kit**: Surge's kit maker. Short files are hits as they are, long ones are chopped at their
  attacks; each hit goes to the slot it sounds most like.
- **+ micro kit**: six grains cut at the loudest attacks for slots 3–8, from 60 ms (slot 3) down to
  5 ms (slot 8): the deeper a burst level, the smaller its grain. Kick and snare are copied from the
  kit loaded now. Recordings with lots of attacks (breaks, field recordings, junk percussion) give
  the best grains.

**On a computer** (the same code):
```
build-desktop/frond-kit micro  kits/mine  a.wav b.wav --keep kits/frond-printed
build-desktop/frond-kit drums  kits/mine  folder/*.wav
build-desktop/frond-kit import /path/to/surge/kits/foo kits/foo
scripts/deploy-kits.sh <ssp-host>          # every folder in kits/ -> /media/BOOT/frond/kits
```

**Starter kits** in `kits/`: *frond-printed* (Frond's synths, each printed with one effect) and
*frond-grains* (a dense Frond pattern chopped into micro grains, with the printed kick and snare).
`build-desktop/frond-kit starter kits` prints them again.

---

## CPU meter

The title line shows this module's own CPU load on the right: *CPU 3.2%* is the average over the
last second, *peak 9%* the slowest single audio block of the last two seconds (orange from 50%, red
from 80%), and *CPU idle* when the module gets no audio (not patched). 100% would mean a block took
as long as the audio it made. The SSP's own meter shows the whole patch block by block, so it jumps;
these numbers are for this module alone, and steadier.

## When something seems wrong

- **"not running – patch Mix FL / Mix FR"**: the SSP does not run unpatched modules.
- **No bursts**: the status says *bursts* in grey: *Gate mode* is *hold* and no gate is high, or a
  *toggle* switched them off (press GATE). Or *Spawn from* is *gate*, *Branch* is 0, or there are
  no kick and snare hits to answer (*Hits* 0 or *Chance* 0).
- **The tempo is wrong** (half, double, six times): *MIDI clk* or *Clock in* (SETUP CLOCK) does not
  match what the clock sends. Standard MIDI clock is 24 ppqn; Teletype's `I2M.CLK` sends one pulse
  per call.
- **RUN is lit but nothing moves, or the status says WAIT**: *Sync* is *locked* and the clock has
  stopped, or Frond is waiting for the clock's bar line. Start the clock, or set *Sync* to *free*.
- **A locked loop doesn't sound the same**: the room still turns over *Rotate bars*, and inputs or
  notes add hits. Set *Rotate bars* to the lock length.
- **A CC jumps two parameters**: it is learned and also one of the fixed CCs: *Fixed CC* off.
- **The screen feels slow on very dense settings**: the main view draws up to 400 recent hits
  (`kDrawHits` in `ssp/Source/PluginEditor.cpp`); a lower number draws faster.
- **The main view draws wrongly** (blocks, missing threads): `touch /tmp/frond-nogl` switches to
  the plain software drawing (no animation), `rm` it to go back to the GPU.

**Diagnostics** (from a shell on the SSP):
```
touch /tmp/frond-debug   # every 2 s: /tmp/frond-state.txt (transport, clock, inputs, MIDI, hits)
rm /tmp/frond-debug      # stop
touch /tmp/frond-shot    # the next GPU frame -> /tmp/frond-shot.ppm, what GL said -> /tmp/frond-gl.txt
touch /tmp/frond-reload  # build the shaders again, from /tmp/frond.vert / /tmp/frond.frag if there
```
(The `/tmp/frond-*` files are checked every 2 s.)

---

## Building

```
core/      engine (plain C++17, no JUCE): Engine, Mutate, Kits
desktop/   frond-tests, frond-render, frond-kit
ssp/       the SSP plugin (TheTechnobear's framework): processor, main view, kit browser, kit maker
tools/     preview.py (draws the main screen from a render's hit log)
kits/      starter kits
scripts/   test.sh, build-ssp.sh, deploy.sh, deploy-kits.sh
toolchain/ xcSSP-appleclang.cmake (cross-compile from macOS)
```

It uses `../surge` from this repository (Surge's core: the dice, the WAV reader, the kit maker) and a
checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) next to the repository
(`../SSP-technobear`); `KETTE_ROOT` and `TB_SSP_ROOT` override both.

```
scripts/test.sh                  # engine tests + 16 s renders of nine presets (build-desktop/renders)
scripts/build-ssp.sh             # -> build-ssp/frond.so
scripts/deploy.sh <ssp-host>     # -> /media/BOOT/plugins/frond.so, then restart the SSP

FROND_HITS=hits.csv build-desktop/frond-render 8 x.wav dense   # a render's hits ...
tools/preview.py hits.csv screen.png                          # ... drawn as the main screen
```
