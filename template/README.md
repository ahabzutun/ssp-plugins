# template

The starting point for a new module. Don't build it here: make a module from it.

```
scripts/new-plugin.sh <name> ["one-line description"] [PLUGIN_CODE]
```

copies this folder to `<name>/`, renames everything (`tmpl` → name, `Tmpl` → Name, `TMPL` → NAME,
`Tmpc` → PLUGIN_CODE, `TMPL_DESCRIPTION` → the description), makes `README.template.md` the module's
README and links `<name>.so` into SSP Manager's staging folder.

What you get is a working module, the same architecture as Surge and Hypha in a small size:
a seeded 16-step pattern of sine pings with clock / reset / trig inputs, pitch and chance CV,
Mix L/R and a Hit trigger out, MIDI notes and clock, a paged parameter view, an About view, a
compact view, state link, MIDI reconnect by name and a debug file. Replace the engine with yours
and grow the rest.

| folder | what |
|---|---|
| `core/` | the engine: plain C++17, no JUCE, no SSP; real-time safe |
| `desktop/` | native tests (`<name>-tests`) and an offline renderer (`<name>-render`) |
| `ssp/` | the plugin on TheTechnobear's framework: processor, editor, compact editor, entry points |
| `scripts/` | `test.sh`, `build-ssp.sh`, `deploy.sh` |
| `toolchain/` | cross-compile from macOS (Apple clang + homebrew arm binutils) |

It uses `../surge` (Surge's core: `kette::Rng`, the WAV reader; `ssp/Source/StateLink.*`) and
TheTechnobear's SSP checkout next to the repository; `KETTE_ROOT` and `TB_SSP_ROOT` override both.
