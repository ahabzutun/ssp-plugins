# template

The starting point for a new module. Don't build it here: make a module from it.

```
scripts/new-plugin.sh <name> ["one-line description"] [PLUGIN_CODE]
```

copies this folder to `<name>/`, renames everything (`tmpl` → name, `Tmpl` → Name, `TMPL` → NAME,
`Tmpc` → PLUGIN_CODE, `TMPL_DESCRIPTION` → the description), makes `README.template.md` the module's
README and links `<name>.so` into SSP Manager's staging folder.

What you get is a working module with everything the other modules share, in a small size: a
seeded 16-step pattern of pings with clock / reset / trig inputs, pitch and chance CV, Mix L/R and a
Hit trigger out, MIDI notes and clock, a paged parameter view, an About view, a compact view, and
**content**: a *sound* (one WAV in `/media/BOOT/<name>/sounds/`) that the pings play, chosen in a
SOUNDS browser, made on the module from WAVs in a MAKE screen, loaded on a worker thread and handed
to the audio thread, saved with the patch and reported to the grid macros. Replace the engine and
the sound with your module's own and grow the rest.

| folder | what |
|---|---|
| `core/` | the engine and the content (`Sound.h`: load, make): plain C++17, no JUCE, no SSP; real-time safe |
| `desktop/` | native tests (`<name>-tests`) and an offline renderer (`<name>-render`, optionally with a sound) |
| `ssp/` | the plugin on TheTechnobear's framework: processor, editor, sound browser, maker, compact editor, entry points |
| `scripts/` | `test.sh`; `build-ssp.sh`, `deploy.sh` (call `common/scripts` with the module's name) |
| `toolchain/` | cross-compile from macOS (a link to `common/toolchain`) |

Shared code it uses, never copies (see `common/sspkit/README.md`):

| from | what the template does with it |
|---|---|
| `common/sspkit` `ListBrowser` | `SoundBrowser`: the SOUNDS screen (load, make, no sound, DELETE) |
| `common/sspkit` `WavPicker` | `MakeView`: the NEW SOUND screen (pick WAVs, MAKE) |
| `common/sspkit` `HandOver` | the sound from the loader / maker thread to the audio thread |
| `common/sspkit` `EditorGate` / `GateClient` | repaint on a parameter or view change, else every 100 ms |
| `common/sspkit` `CpuMeter` | audio time, in the SSP's title line |
| `common/sspkit` `StateLink` | grid macros on the Pi snapshot and recall it, the sound by name |
| `common/sspkit` `Housekeeper`, `MidiByName`, `ShiftKeys` | 100 ms housekeeping, MIDI reconnect by name, shift buttons |
| `common/audio` (`ahz`) | WAV reading / writing, files |

Its `ssp/CMakeLists.txt` and `desktop/CMakeLists.txt` list only the module's own parts; the rest is
`common/cmake` (`ssp_plugin(...)`, `desktop.cmake`): TheTechnobear's SSP checkout next to the
repository and Surge's core (`kette_core`: `kette::Rng`, and it brings `common/audio`);
`TB_SSP_ROOT` and `KETTE_ROOT` override both.
`tools/screens/render.sh template` draws its screens on the Mac.
