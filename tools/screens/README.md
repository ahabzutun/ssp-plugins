# screens

Renders a module's browser and maker screens on the Mac, without the SSP: builds the module's real
`PluginEditor` natively with TheTechnobear's framework and JUCE, drives it the way the SSP's buttons
would (views, encoder turns and pushes, soft buttons) and writes each screen as a 1600 × 480 PNG.

Use it to check UI changes, above all refactors that must not change a pixel:

```
tools/screens/render.sh surge                                  # -> build-screens/out-surge
git worktree add --detach /tmp/ref HEAD~1                      # the code before the change
tools/screens/render.sh surge /tmp/old-surge /tmp/ref
tools/screens/compare.py /tmp/old-surge build-screens/out-surge
```

`compare.py` prints `same`, or the box where pixels differ. Renders are deterministic: the same code
gives the same files.

How it works:

- Modules: `surge`, `frond`, `hypha`, `spore`, `trip`, `template`.
- `card.py` writes the same test card to `/tmp/BOOT` before every render (samples in 16 / 24-bit /
  float / mono, Surge and Frond kits, patterns, Hypha packs, Spore maps, Trip packs, template
  sounds, with fixed file times). The module's sources are compiled from copies in which
  `/media/BOOT` becomes `/tmp/BOOT`.
- Trip's crash handler is stubbed (it needs the SSP's Linux `ucontext`).
- `main.cpp` holds the scenes per module (`SCREENS_MOD_<name>`). It reaches the editor's views with
  `#define private public` around `PluginEditor.h` — a test-only trick, nothing in the modules changes
  for it.
- GPU drawing (FrondGL, CloudGL) is stubbed (`glstubs.cpp`). Frond's geometry itself
  (`FrondGeometry.cpp`) is real, so its main view is painted by the software fallback: the scenes
  `main-mycelium-*` play the processor for a few bars first.
- The first build of a module compiles JUCE (a few minutes); later ones are incremental. Build folders
  are `build-screens/<module>-<tree id>` (ignored by git).

Fonts are the Mac's, not the SSP's: compare renders with renders, not with photos of the module.
