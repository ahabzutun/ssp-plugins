# sspkit

SSP-side code shared by every module in this repository. One copy here; modules never keep their own.

| file | what |
|---|---|
| `StateLink.h/.cpp` | reports the loaded content and all parameters to the Pi's grid macros and recalls them (UDP port 47140 or SysEx); see *Architecture → State link* |
| `CpuMeter.h` | processBlock time / block duration, 1 s average + 2 s peak, drawn in the title line |
| `EditorGate.h` | the repaint gate around the editor (include in `SSPApi.cpp` only, after `SSPApi.h`) and `GatedPluginInterface` |
| `GateClient.h` | what an editor tells the gate (`minFrameMs`, `changedSinceLastPaint`, `overlay`, `drawGL`), `ParamWatch`, frame counters |
| `Housekeeper.h` | the plugin's own housekeeping thread (`start(periodMs, fn(tick))`, `stop()` wakes and joins at once) |
| `MidiByName.h` | MIDI input by name: `toXml` / `fromXml` around the base class's, `reconnect(id)` every 2 s |
| `ShiftKeys.h` | the two shift buttons: `left(v)` / `right(v)` are true on a lone release (both together = MIDI learn) |
| `HandOver.h` | kits / packs / maps from a worker to the audio thread: `offer(next)` on the worker, `apply(install)` on the audio thread; never frees or blocks there |
| `ListCursor.h` | selection + scroll of a 9-row list: `move`, `centre`, `keep` (stay on the same entry after a rescan), `clamp` |
| `ListBrowser.h/.cpp` | the browser screen (kits, patterns, packs, maps): title, path, rows, preview, status, soft-button labels, DELETE → SURE? |
| `WavPicker.h/.cpp` | the maker screen: browse the card, pick WAVs (or a whole folder), module settings on spare encoders, MAKE with progress |
| `sspkit.cmake` | `sspkit_add(<target>)`: include path + sources |

`HandOver`, `ShiftKeys`, `Housekeeper` and `ListCursor` are plain C++ with tests (also under AddressSanitizer and
ThreadSanitizer, and on the SSP): `cmake -S common/sspkit/tests -B build-sspkit -G Ninja && cmake
--build build-sspkit && ./build-sspkit/sspkit-tests`.

```cpp
// PluginProcessor.h
sspkit::Housekeeper house_;
sspkit::MidiByName midiIn_;
sspkit::HandOver<kette::Kit> kitSlot_;
// constructor / destructor
house_.start(100, [this](unsigned tick) { releaseTriggers(); if (tick % 20 == 0) housekeeping(); });
stateLink_->stop(); house_.stop();
// worker
kitSlot_.offer(kit.release());
// audio thread, at the top of processBlock
kitSlot_.apply([this](kette::Kit* k) { player_.setKit(k); });  // nothing may read the old one after this
// PluginEditor.h
sspkit::ShiftKeys shift_;  // onRightShiftButton: if (!shift_.right(v)) return;
```

Use it from a module's `ssp/CMakeLists.txt`, after `juce_add_plugin`:

```cmake
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/sspkit/sspkit.cmake)
sspkit_add(MYPLUGIN)
```

## Repaint gate

The host asks for the editor image ~17–18 times a second and TheTechnobear's framework repaints the
whole 1600 × 480 editor in software each time (12–15 ms on the SSP). The gate paints right away after a
button, an encoder or the screen being shown, or when the editor says something changed; otherwise at
most every `minFrameMs()`, copying the last image in between (the host's buffer is shared: always
written).

```cpp
// SSPApi.cpp
#include "SSPApi.h"
#include "EditorGate.h"  // after SSPApi.h
...
return new sspkit::GatedPluginInterface(new PluginProcessor(), { "mymodule" });  // or GLWhenShown / GLWhenRendered

// PluginEditor.h
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
    double minFrameMs() override { return view_ == V_MAIN ? 0.0 : 100.0; }  // 0 = animates in the paint
    bool changedSinceLastPaint() override { return watch_.changed(processor_, double(view_)); }
    sspkit::ParamWatch watch_;
```

A view that animates in its software paint (Hypha's cloud geometry, Spore's trails) returns 0 from
`minFrameMs()` until that animation moves to `overlay()` (pixels written into the host's buffer every
frame, as Thrum's GR bars) or to GL. The compact UI and the system screen are not GateClients and pass
through ungated.

Diagnostics: `touch /tmp/<name>-snap` on the SSP → the next frame goes to `/tmp/<name>-screen.raw`
(1600 × 480 B G R A; PIL `Image.frombytes('RGBA', (1600, 480), d, 'raw', 'BGRA')`).

| module | gate |
|---|---|
| Surge | 100 ms; repaints on parameter / view / step change and while a hit flash is lit |
| Hypha | main view every frame (geometry built in the paint), others 100 ms; GL once per rendered frame |
| Spore | main view every frame (trails), others 100 ms |
| Frond | 100 ms; parameters + view; GL while shown |
| Trip | 100 ms; buttons / encoders only |
| Thrum | 250 ms; parameter serial; GR bars + dot as overlay |
| template | 100 ms; parameters + view |

## Browser and maker screens

`ListBrowser` and `WavPicker` are `ssp::BaseEditor`s that do the drawing, the cursor, the encoders and
the shift keys; a module says only what is in the list and what happens on a push. Colours and the
title / path / row geometry come from a `Style`, so each module keeps its own look.

```cpp
class KitBrowser : public sspkit::ListBrowser {
    void scan() override;                       // fill your list (on open, after a delete)
    int count() const override;
    Row row(int i) const override;              // text, colour, header?
    void activate(int i) override;              // encoder push / LOAD
    Status status() const override;             // bottom line, or {} for none
    // optional: subtitle, drawPreview, drawButtons, onSoftButton, fixedEntries,
    //           emptyHint / drawEmptyHint, deletable / deleteEntry / entryName
};

class MakeView : public sspkit::WavPicker {
    String title() const override;
    void startMake(const StringArray& files) override;  // hand the picks to the maker thread
    MakeState makeState() const override;                // busy, progress, status
    // optional: isSetting / changeSetting / drawSettings (encoders 2-4), plan, help, drawPanel
};
```

| module | browser | maker |
|---|---|---|
| Surge | kits, patterns (`KitBrowser`, `PatternBrowser`) | `MakeView` |
| Frond | kits | `MakeView` |
| Hypha | packs | `MakeView` (+ fragments on encoder 4) |
| Spore | maps | `MakeView` (one file, own panel) |
| Trip | packs (16-cell preview) | own `MakeView` (its own design) |
| template | sounds (`SoundBrowser`) | `MakeView`: the smallest example of both |

`tools/screens` renders all of these on the Mac; ports were checked pixel for pixel against the code
before them.

## Toolchain

The cross-compile toolchain lives in `common/toolchain/`; each module's `toolchain/xcSSP-appleclang.cmake`
is a symlink to it, so `-DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake` still works.

Change a file here and every module picks it up on its next build: rebuild them all
(`for m in surge hypha spore frond trip thrum; do (cd $m && scripts/build-ssp.sh); done`).
