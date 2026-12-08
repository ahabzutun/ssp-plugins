# ssp-plugins

Modules for the [Percussa SSP](https://www.percussa.com/), built on
[TheTechnobear's SSP framework](https://github.com/TheTechnobear/SSP).

| module | what it is |
| --- | --- |
| [**Surge**](surge/) | A chain-reaction drum machine: eight drum boxes wired together; each wire has a chance, a delay and a velocity, so patterns build themselves and keep changing. Rolls, pauses (cut, hold, throw, tape stop, rush, half time), per-box tune / decay / pick mode, reverb sends and throws, a kit maker that sorts hits into kick / snare / hat …, patterns, "forgot to record" takes, MIDI clock in. |
| [**Hypha**](hypha/) | A particle-network sampler: a sample is cut into fragments that drift as particles; touching the swarm, the clock or an audio input sets off chains between neighbours, and fragments that come close melt into each other. Packs made on the module, Auto phrases, MIDI clock in. |
| [**Spore**](spore/) | A spectral-spatial voice: a sound analysed into up to 64 partials (sine plus noise band each, with its own gate) that move through a room around four speakers or two. Fields (rotate, orbit, drift, wave, gyre), Doppler and air, probabilistic pulses on a clock, FM/AM per partial, maps made on the module from WAVs, Vutu `.utu` maps, CV outputs that follow the sound. |
| [**Frond**](frond/) | A fractal percussion machine: a kick and a snare whose hits grow bursts, recursive splits of time into ever smaller hits, each with its own microtiming, effects (crush, decimate, drive, filter) and place in a quad room. Run, speed, gate, mutate and undo for live play; lockable seeds; kits made on the module (drum kits or micro grains), Surge kits imported. |
| [**Trip**](trip/) | A 4-channel field-recording morpher: 16 recordings run at once as seamless endless loops (built once, streamed from the card) on a 4×4 grid; an X/Y cursor with spread and glide morphs through them, a quad room places each one (angle, distance, width, a rear copy, rotation free or synced to a clock), a multimode filter shapes the master. Then a digital degrade: a codec losing bitrate, a call falling apart (water, stutters, freezes), sample-rate reduction. Packs made on the module or with `trip-pack`, a pack browser, MIDI notes for the 16 cells. |
| [**Sora**](sora/) | A quad live spectral freeze and morph: four channels through a high-resolution STFT (up to 16384 points, overlap 16), frozen at any moment into partials that keep playing; four layers per channel, morphed by a front sweeping across frequency while each partial glides to its partner. Blur, Thin, Tilt, Shift; a Room that spreads the frozen partials around the outputs by pitch and turns them; frosts (frozen layers as WAVs, any WAV loads as a layer), layers kept with the patch. |
| [**Thrum**](thrum/) | A quad multiband compressor: 2–4 bands over FL FR RL RR, Linkwitz-Riley crossover that adds back up flat, per-band threshold / ratio / attack / release / makeup / range, lift (upward compression), auto release, channel linking (independent, front-rear, left-right, all), parallel mix, an external sidechain that ducks band by band, and each band's gain reduction as CV. All four channels run as one NEON register: three bands take under 1 % of a core at 48 kHz. |
| [**Veya**](veya/) | A low-latency spectral retune and warp for drums: four lanes (5–11 ms delay), each sound's peaks pulled toward a tuning (built-in scales, Scala `.scl` files) and moved along one frequency curve (up to 8 points, Warp, Bend around a pivot, Shift), with per-point boosts and cuts, glide and shaping of purity, time and energy. |

All of them talk to a controller host over a small text protocol (`ssp/Source/StateLink.*`: what pack, kit or map is
loaded and every parameter, over UDP or MIDI SysEx), so a snapshot system outside the SSP can save and
recall them.

## Building

Each module builds on its own; see its README. You need:

- the SSP buildroot (`~/SDKs/buildroot/arm-rockchip-linux-gnueabihf_sdk-buildroot`)
- a checkout of [TheTechnobear/SSP](https://github.com/TheTechnobear/SSP) with submodules next to this
  repository (`../SSP-technobear`), or `TB_SSP_ROOT` pointing at one
- on macOS: `brew install cmake ninja arm-linux-gnueabihf-binutils` (the toolchain files use Apple clang)

```
cd surge && scripts/build-ssp.sh     # -> surge/build-ssp/surge.so
cd hypha && scripts/build-ssp.sh     # -> hypha/build-ssp/hypha.so (uses ../surge's core)
cd spore && scripts/build-ssp.sh     # -> spore/build-ssp/spore.so (uses ../surge's core)
cd frond && scripts/build-ssp.sh     # -> frond/build-ssp/frond.so (uses ../surge's core)
cd trip && scripts/build-ssp.sh      # -> trip/build-ssp/trip.so (uses ../surge's core and ../sora's pffft)
cd thrum && scripts/build-ssp.sh     # -> thrum/build-ssp/thrum.so (uses ../surge's core)
cd sora && scripts/build-ssp.sh      # -> sora/build-ssp/sora.so (uses ../surge's core)
cd veya && scripts/build-ssp.sh      # -> veya/build-ssp/veya.so (uses ../surge's core and ../sora's pffft)
```

Copy the `.so` files to `/media/BOOT/plugins` on the SSP's card and restart it.

## New modules

`template/` is a small working module with the same architecture as Surge and Hypha (engine in plain
C++ with desktop tests, the SSP layer on TheTechnobear's framework). Start a new one with

```
scripts/new-plugin.sh <name> "one-line description" [PLUGIN_CODE]
cd <name> && scripts/test.sh && scripts/build-ssp.sh
```

A **drum** module plays through [`common/drumio`](common/drumio/): one shared clock (own BPM, MIDI,
Clock input, auto), mode (sequencer / triggers / both), MIDI notes (drum map or pitched, control
notes) and trigger inputs, as in Surge and Frond. Its README shows the few lines a plugin needs.

Every module shares:

| folder | what |
|---|---|
| [`common/sspkit`](common/sspkit/) | the screen repaint gate, CPU meter, browser and maker screens (`ListBrowser`, `WavPicker`), state link for the Pi's grid macros, hand-over to the audio thread, MIDI by name, housekeeping |
| [`common/audio`](common/audio/) | WAV reading / writing, file helpers |
| `common/cmake` | `ssp-plugin.cmake` (the framework, Surge's core, `ssp_plugin(...)`: a module's `ssp/CMakeLists.txt` lists only its own sources), `desktop.cmake` |
| `common/scripts` | `build-ssp.sh`, `deploy.sh` (each module's `scripts/` call them with its name) |
| `common/toolchain` | the cross-compile toolchain (each module's `toolchain/` links to it) |
| [`tools/screens`](tools/screens/) | renders a module's screens on the Mac, to check UI changes |
| [`tools/perf`](tools/perf/) | `tour.sh`: a whole-SSP CPU recording per module and screen while you play (every module reports through `common/sspkit/PerfDump.h`), with the slowest blocks and spikes |

Fix a shared thing there once, not in each module.

## Credits

- Hypha is a homage to [MYCEL](https://voboku.gumroad.com/l/mycel) by voboku; no MYCEL code is used.
- Spore is inspired by [Sumu](https://madronalabs.com) by Madrona Labs; no Sumu code or presets are used.
  It reads `.utu` maps, the format of Madrona's analysis app Vutu.
- Frond is an original design; its kit maker is Surge's.
- Trip is an original design.
- Thrum is an original design, informed by Schist, the IEM multiband compressor (Markus Huber,
  *Multiband Compression for Ambisonics*, 2020), EasyEffects and FabFilter Pro-MB; no code from them
  is used. Its filters follow Andy Simper's (Cytomic) trapezoidal state-variable filter.
- Surge started from the idea of the CRD Machine chain-reaction drum machine; no CRD code or presets are
  included.
- Veya is inspired by Aquirosa's spectral warp and retune; no Aquirosa code is used.
- Built on TheTechnobear's SSP framework and his fork of JUCE.

## License

Copyright (C) 2026 ahabzutun

GNU Affero General Public License v3.0 (see [LICENSE](LICENSE)), as TheTechnobear's framework these
modules are built on.
