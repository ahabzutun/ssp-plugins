// Renders a module's browser / maker screens to PNGs, by driving its real editor the way the SSP's
// buttons would. For before/after comparisons of UI changes; see README.md. Not part of any plugin.
//   screens <out-dir>      (tools/screens/render.sh builds and runs it)
#include "PluginProcessor.h"

#define private public
#define protected public
#include "PluginEditor.h"
#undef private
#undef protected

#include <juce_gui_basics/juce_gui_basics.h>

using namespace juce;

static void shot(PluginEditor& ed, const String& dir, const String& name) {
    Image img(Image::ARGB, 1600, 480, true);
    {
        Graphics g(img);
        g.fillAll(Colours::black);
        ed.paintEntireComponent(g, true);
    }
    File f(dir + "/" + name + ".png");
    f.deleteFile();
    FileOutputStream out(f);
    PNGImageFormat().writeImageToStream(img, out);
    std::printf("%s\n", f.getFullPathName().toRawUTF8());
}

// one push and release, as the SSP sends them
template <class V> static void push(V& v, unsigned enc) { v.onEncoderSwitch(enc, true); v.onEncoderSwitch(enc, false); }
template <class V> static void turn(V& v, int n) { for (int i = 0; i < std::abs(n); ++i) v.onEncoder(0, n > 0 ? 1.0f : -1.0f); }
template <class V> static void button(V& v, unsigned b) { v.onButton(b, true); v.onButton(b, false); }
template <class V> static void turnEnc(V& v, unsigned enc, int n) {
    for (int i = 0; i < std::abs(n); ++i) v.onEncoder(enc, n > 0 ? 1.0f : -1.0f);
}
// an empty folder: what the browser says when there is nothing to choose
static void emptyFolder(const char* path) {
    File(path).deleteRecursively();
    File(path).createDirectory();
}

// Feeds the CPU meter blocks that take as long as they last (peak 100 %) and some idle ones, so it
// shows its widest text. Needs the meter to have seen a quarter second of blocks.
[[maybe_unused]] static void busyMeter(CpuMeter& m) {
    m.prepare(48000.0);
    for (int i = 0; i < 400; ++i) {
        CpuMeter::Scope s(m, 64);  // 1.33 ms of audio
        if (i % 20 == 0) {
            const auto end = CpuMeter::Clock::now() + std::chrono::microseconds(1400);
            while (CpuMeter::Clock::now() < end) {}
        }
    }
}

int main(int argc, char** argv) {
    ScopedJuceInitialiser_GUI gui;
    const String dir = argc > 1 ? argv[1] : "/tmp/screens/out";
    File(dir).createDirectory();
    auto* proc = new PluginProcessor();
    auto* ed = new PluginEditor(*proc);
    ed->setSize(1600, 480);
    auto show = [&](unsigned v) {
        ed->setView(v);
    };
#if SCREENS_MOD_surge
    show(PluginEditor::V_KITS);
    shot(*ed, dir, "kits-0");
    turn(*ed->kits_, 2);
    shot(*ed, dir, "kits-1-kit");
    button(*ed->kits_, 7);
    shot(*ed, dir, "kits-2-armed");
    turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-3-moved");
    turn(*ed->kits_, -10);
    turn(*ed->kits_, 1);
    show(PluginEditor::V_MAKE);
    shot(*ed, dir, "make-0");
    push(*ed->make_, 0);  // into drums/
    shot(*ed, dir, "make-1-folder");
    turn(*ed->make_, 2);
    push(*ed->make_, 0);  // pick a-float
    turn(*ed->make_, 2);
    push(*ed->make_, 0);  // pick b-16
    shot(*ed, dir, "make-2-picked");
    push(*ed->make_, 1);  // + the rest of the folder
    shot(*ed, dir, "make-3-folder-picked");
    turn(*ed->make_, -20);
    push(*ed->make_, 0);  // up, lands on drums/
    shot(*ed, dir, "make-4-up");
    turn(*ed->make_, 2);
    push(*ed->make_, 0);  // pick top.wav as well
    shot(*ed, dir, "make-5-root-pick");
    turn(*ed->make_, -1);
    push(*ed->make_, 0);  // into pads/: a file over a minute (m:ss)
    shot(*ed, dir, "make-6-pads");
    show(PluginEditor::V_PATTERNS);
    shot(*ed, dir, "patterns-0");
    turn(*ed->patterns_, 1);
    shot(*ed, dir, "patterns-1");
    button(*ed->patterns_, 7);
    shot(*ed, dir, "patterns-2-armed");
    for (int i = 0; i < 30; ++i) turn(*ed->patterns_, 1);
    shot(*ed, dir, "patterns-3-end");
    // destructive, last: delete a pattern near the end, then a kit
    turn(*ed->patterns_, -3);
    button(*ed->patterns_, 7);
    button(*ed->patterns_, 7);
    shot(*ed, dir, "patterns-4-deleted");
    button(*ed->patterns_, 7);
    button(*ed->patterns_, 3);  // another button disarms
    shot(*ed, dir, "patterns-5-disarmed");
    show(PluginEditor::V_KITS);
    turn(*ed->kits_, -10);
    turn(*ed->kits_, 2);  // "empty one"
    button(*ed->kits_, 7);
    button(*ed->kits_, 7);
    shot(*ed, dir, "kits-4-deleted");
    // title lines with a kit and a busy CPU meter (its widest text): main, WIRES, BOX
    ed->processor_.loadKitAsync("/tmp/BOOT/surge/kits/rust kit");
    Thread::sleep(1000);
    busyMeter(const_cast<CpuMeter&>(ed->processor_.cpuMeter()));
    show(PluginEditor::V_MAIN);
    shot(*ed, dir, "title-main");
    show(PluginEditor::V_WIRES);
    shot(*ed, dir, "title-wires");
    show(PluginEditor::V_BOX);
    shot(*ed, dir, "title-box");
    emptyFolder("/tmp/BOOT/surge/kits");
    show(PluginEditor::V_MAIN);
    show(PluginEditor::V_KITS);
    shot(*ed, dir, "kits-5-empty");
#elif SCREENS_MOD_frond
    show(PluginEditor::V_KITS);
    shot(*ed, dir, "kits-0");
    turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-1-make");
    turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-2-micro");
    turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-3-kit");
    turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-4-over-header");
    turn(*ed->kits_, 2);
    shot(*ed, dir, "kits-5-surge");
    turn(*ed->kits_, -1);
    shot(*ed, dir, "kits-6-back");
    for (int i = 0; i < 30; ++i) turn(*ed->kits_, 1);
    shot(*ed, dir, "kits-7-end");
    ed->make_->setMode(PluginProcessor::MAKE_DRUMS);
    show(PluginEditor::V_MAKE);
    shot(*ed, dir, "make-0");
    push(*ed->make_, 0);
    turn(*ed->make_, 2);
    push(*ed->make_, 0);
    turn(*ed->make_, 2);
    push(*ed->make_, 0);
    shot(*ed, dir, "make-1-picked");
    push(*ed->make_, 1);
    shot(*ed, dir, "make-2-folder-picked");
    show(PluginEditor::V_KITS);
    ed->make_->setMode(PluginProcessor::MAKE_MICRO);
    show(PluginEditor::V_MAKE);
    shot(*ed, dir, "make-3-micro");
    // The main view after some bars of a growing, cascading patch. GL is stubbed, so this is the
    // software fallback of the same geometry the GPU draws on the SSP.
    {
        auto& pr = proc->params_;
        auto setv = [](RangedAudioParameter& p, float v) { p.setValueNotifyingHost(p.convertTo0to1(v)); };
        proc->prepareToPlay(48000.0, 128);
        AudioBuffer<float> buf(std::max<int>(PluginProcessor::I_MAX, PluginProcessor::O_MAX), 128);
        MidiBuffer midi;
        auto play = [&](double seconds) {
            for (int i = 0; i < int(seconds * 48000.0 / 128.0); ++i) {
                buf.clear();
                proc->processBlock(buf, midi);
            }
        };
        setv(pr.io.clock, float(drumio::Clock::Own));  // here every input counts as patched
        setv(pr.wander, 0.75f);
        setv(pr.contagion, 0.8f);
        setv(pr.weather, 0.7f);
        setv(pr.mutation, 0.4f);
        setv(pr.run, 1.0f);
        play(9.3);
        show(PluginEditor::V_MAIN);
        shot(*ed, dir, "main-mycelium-tree");
        setv(pr.shape, float(frond::SHAPE_MIXED));
        setv(pr.theme, float(frond::THEME_CLUSTERS));
        setv(pr.bloom, 0.7f);
        play(8.7);
        Thread::sleep(60);  // the view rebuilds its geometry at most every 45 ms
        shot(*ed, dir, "main-mycelium-gestures");
    }
    show(PluginEditor::V_SOUND);
    shot(*ed, dir, "sound-0");
    ed->sound_->onDownButton(true);
    ed->sound_->onDownButton(false);
    ed->sound_->onDownButton(true);
    ed->sound_->onDownButton(false);
    shot(*ed, dir, "sound-1-filter");
#elif SCREENS_MOD_hypha
    show(PluginEditor::V_PACKS);
    shot(*ed, dir, "packs-0");
    turn(*ed->packs_, -1);
    shot(*ed, dir, "packs-1-make");
    turn(*ed->packs_, 2);
    shot(*ed, dir, "packs-2-broken");
    turn(*ed->packs_, 1);
    shot(*ed, dir, "packs-3-forest");
    turn(*ed->packs_, 1);
    shot(*ed, dir, "packs-4-long");
    button(*ed->packs_, 7);
    shot(*ed, dir, "packs-5-armed");
    show(PluginEditor::V_MAKE);
    shot(*ed, dir, "make-0");
    push(*ed->make_, 0);
    turn(*ed->make_, 2);
    push(*ed->make_, 0);
    turn(*ed->make_, 2);
    push(*ed->make_, 0);
    shot(*ed, dir, "make-1-picked");
    turnEnc(*ed->make_, 3, -5);  // fragments
    push(*ed->make_, 3);         // a settings encoder's push does nothing
    shot(*ed, dir, "make-2-fragments");
    push(*ed->make_, 1);
    turn(*ed->make_, -20);
    push(*ed->make_, 0);
    turn(*ed->make_, 1);
    push(*ed->make_, 0);  // pads/
    turn(*ed->make_, 1);
    push(*ed->make_, 0);
    turn(*ed->make_, -1);
    push(*ed->make_, 0);  // up
    turn(*ed->make_, 1);
    push(*ed->make_, 0);  // top.wav: 7+ picks
    shot(*ed, dir, "make-3-many");
    show(PluginEditor::V_PACKS);
    turn(*ed->packs_, 20);
    button(*ed->packs_, 7);
    button(*ed->packs_, 7);
    shot(*ed, dir, "packs-6-deleted");
    emptyFolder("/tmp/BOOT/hypha/packs");
    show(PluginEditor::V_MAIN);
    show(PluginEditor::V_PACKS);
    shot(*ed, dir, "packs-7-empty");
#elif SCREENS_MOD_spore
    show(PluginEditor::V_MAPS);
    shot(*ed, dir, "maps-0");
    turn(*ed->maps_, -1);
    shot(*ed, dir, "maps-1-make");
    turn(*ed->maps_, 2);
    shot(*ed, dir, "maps-2-bell");
    turn(*ed->maps_, 1);
    shot(*ed, dir, "maps-3-sub");
    button(*ed->maps_, 7);
    shot(*ed, dir, "maps-4-armed");
    button(*ed->maps_, 7);
    shot(*ed, dir, "maps-5-deleted");
    show(PluginEditor::V_MAKE);
    shot(*ed, dir, "make-0");
    push(*ed->make_, 0);  // drums/
    turn(*ed->make_, 2);
    push(*ed->make_, 0);  // pick one
    shot(*ed, dir, "make-1-picked");
    turn(*ed->make_, 2);
    push(*ed->make_, 0);  // another replaces it
    push(*ed->make_, 1);  // encoder 2 is a setting: its push does nothing
    shot(*ed, dir, "make-2-replaced");
    turnEnc(*ed->make_, 1, -3);
    turnEnc(*ed->make_, 2, 2);
    turnEnc(*ed->make_, 3, 5);
    shot(*ed, dir, "make-3-settings");
    push(*ed->make_, 0);  // unpick
    shot(*ed, dir, "make-4-unpicked");
    emptyFolder("/tmp/BOOT/spore/maps");
    show(PluginEditor::V_MAIN);
    show(PluginEditor::V_MAPS);
    shot(*ed, dir, "maps-6-empty");
#elif SCREENS_MOD_trip
    show(PluginEditor::V_PACKS);
    shot(*ed, dir, "packs-0");
    turn(*ed->packs_, -1);
    shot(*ed, dir, "packs-1-make");
    turn(*ed->packs_, 2);
    shot(*ed, dir, "packs-2-first");
    turn(*ed->packs_, 1);
    shot(*ed, dir, "packs-3-second");
    turn(*ed->packs_, 1);
    shot(*ed, dir, "packs-4-third");
    button(*ed->packs_, 7);
    shot(*ed, dir, "packs-6-delete-armed");
    button(*ed->packs_, 7);
    shot(*ed, dir, "packs-7-deleted");
    emptyFolder("/tmp/BOOT/trip/packs");
    show(PluginEditor::V_MAIN);
    show(PluginEditor::V_PACKS);
    shot(*ed, dir, "packs-5-empty");
#elif SCREENS_MOD_sora
    // channels 0..3 patched in and out (the base class keeps that in protected arrays)
    struct Open : PluginProcessor {
        void patch() {
            for (auto& e : inputEnabled) e = false;
            for (auto& e : outputEnabled) e = false;
            for (int i = 0; i < 4; ++i) inputEnabled[i] = outputEnabled[i] = true;
        }
    };
    static_cast<Open*>(proc)->patch();
    proc->prepareToPlay(48000.0, 128);
    show(PluginEditor::V_MAIN);
    shot(*ed, dir, "main-0-empty");
    // feed chords (a different one per channel and per stretch), capture three layers on all
    AudioBuffer<float> buf(PluginProcessor::I_MAX, 128);
    MidiBuffer midi;
    long t = 0;
    auto feed = [&](double seconds, double base) {
        for (int b = 0; b < int(seconds * 48000 / 128); ++b) {
            buf.clear();
            for (int c = 0; c < 4; ++c)
                for (int i = 0; i < 128; ++i) {
                    const double x = double(t + i) / 48000.0, f = base * (1.0 + 0.06 * c);
                    buf.setSample(c, i, float(0.1 * (std::sin(6.2832 * f * x) + std::sin(6.2832 * f * 1.26 * x) +
                                                     std::sin(6.2832 * f * 1.5 * x))));
                }
            proc->processBlock(buf, midi);
            t += 128;
        }
    };
    auto set = [](RangedAudioParameter& p, float v) { p.setValueNotifyingHost(p.convertTo0to1(v)); };
    feed(1.0, 220.0);
    proc->requestCapture();
    feed(1.0, 330.0);
    proc->requestCapture();
    feed(1.0, 165.0);
    proc->requestCapture();
    feed(0.5, 165.0);
    set(*proc->params_.frz[0], 1.0f);
    set(*proc->params_.frz[2], 1.0f);
    set(proc->params_.grabs, 1.0f);  // freeze holds: play the stored layers
    set(proc->params_.morph, 1.4f);
    feed(2.0, 440.0);
    shot(*ed, dir, "main-1-morph");
    ed->main_->chgParamPage(1, true);  // the SHAPE page (encoders follow)
    set(proc->params_.shift, 5.0f);
    set(proc->params_.tilt, 0.4f);
    set(proc->params_.thin, 0.3f);
    feed(1.0, 440.0);
    shot(*ed, dir, "main-2-page-shape");
    for (int i = 0; i < 3; ++i) ed->main_->chgParamPage(1, true);  // the ROOM page: frozen partials spread around the outputs
    set(proc->params_.room, 1.0f);
    set(proc->params_.spread, 0.8f);
    set(proc->params_.rotate, 0.3f);
    feed(1.5, 440.0);
    shot(*ed, dir, "main-3-page-room");
    // FROSTS: save FL B as a frost (the worker needs blocks running), then load it into FR A
    emptyFolder("/tmp/BOOT/samples/sora");
    proc->saveFrostAsync(0, 1);
    for (int i = 0; i < 400 && proc->frostInfo().busy; ++i) feed(0.02, 440.0);
    show(PluginEditor::V_FROSTS);
    shot(*ed, dir, "frosts-0-saved");
    ed->frosts_->onButton(1, true);  // target FR
    ed->frosts_->onButton(1, false);
    turn(*ed->frosts_, 1);           // the frost
    ed->frosts_->loadSelected();
    for (int i = 0; i < 400 && proc->frostInfo().busy; ++i) feed(0.02, 440.0);
    feed(0.3, 440.0);
    shot(*ed, dir, "frosts-1-loaded");
    show(PluginEditor::V_MAIN);
    feed(0.2, 440.0);
    shot(*ed, dir, "main-4-frost-in-FR");
    // FFT size 16384: the engine is rebuilt and every layer analysed again at the new size
    emptyFolder("/tmp/BOOT/sora/layers");
    for (int i = 0; i < 200; ++i) {  // let the autosave run first (housekeeping, every second)
        feed(0.01, 440.0);
        Thread::sleep(10);
    }
    set(proc->params_.size, 4.0f);
    for (int i = 0; i < 300; ++i) {  // rebuilt within 100 ms, carried within the next 100 ms
        feed(0.01, 440.0);
        Thread::sleep(10);
    }
    feed(0.5, 440.0);
    fprintf(stderr, "screens: after the size change N %d, FL %d %d %d, FR A %d (%s)\n", proc->fftSize(),
            proc->channelView(0).partials[0], proc->channelView(0).partials[1], proc->channelView(0).partials[2],
            proc->channelView(1).partials[0], proc->layerFrost(1, 0).toRawUTF8());
    shot(*ed, dir, "main-5-size-16384");
    // the patch: its layers come back in another instance
    for (int i = 0; i < 200; ++i) {
        feed(0.01, 440.0);
        Thread::sleep(10);
    }
    MemoryBlock state;
    proc->getStateInformation(state);
    {
        const String text = String::fromUTF8(static_cast<const char*>(state.getData()) + 8, int(state.getSize()) - 8);
        const int at = text.indexOf("<SoraLayers");
        fprintf(stderr, "screens: %s\n", at >= 0 ? text.substring(at, text.indexOf(at, "</SoraLayers>") + 13).toRawUTF8() : "no SoraLayers");
    }
    {
        auto* p2 = new PluginProcessor();
        static_cast<Open*>(p2)->patch();
        p2->prepareToPlay(48000.0, 128);
        p2->setStateInformation(state.getData(), int(state.getSize()));
        AudioBuffer<float> b2(PluginProcessor::I_MAX, 128);
        MidiBuffer m2;
        for (int i = 0; i < 800; ++i) {
            b2.clear();
            p2->processBlock(b2, m2);
            Thread::sleep(5);
            if (p2->channelView(0).partials[2] > 0 && p2->channelView(1).partials[0] > 0 && p2->channelView(2).partials[0] > 0) break;
        }
        fprintf(stderr, "screens: restored N %d, FL %d %d %d, FR A %d (%s), RL A %d\n", p2->fftSize(),
                p2->channelView(0).partials[0], p2->channelView(0).partials[1], p2->channelView(0).partials[2],
                p2->channelView(1).partials[0], p2->layerFrost(1, 0).toRawUTF8(), p2->channelView(2).partials[0]);
        delete p2;
    }
    proc->toggleBypass();
    feed(0.2, 440.0);
    shot(*ed, dir, "main-6-bypass");
    show(PluginEditor::V_ABOUT);
    shot(*ed, dir, "about");
#elif SCREENS_MOD_template
    show(PluginEditor::V_MAIN);
    shot(*ed, dir, "main-0");
    show(PluginEditor::V_SOUNDS);
    shot(*ed, dir, "sounds-0");
    turn(*ed->sounds_, 1);
    shot(*ed, dir, "sounds-1-bell");
    turn(*ed->sounds_, 1);
    shot(*ed, dir, "sounds-2-broken");
    button(*ed->sounds_, 7);
    shot(*ed, dir, "sounds-3-armed");
    button(*ed->sounds_, 7);
    shot(*ed, dir, "sounds-4-deleted");
    turn(*ed->sounds_, -10);
    push(*ed->sounds_, 0);  // "+ make a sound": the maker
    shot(*ed, dir, "make-0");
    push(*ed->make_, 0);  // into drums/ (the first line)
    shot(*ed, dir, "make-1-folder");
    turn(*ed->make_, 2);  // past ".." and more/
    push(*ed->make_, 0);
    turn(*ed->make_, 1);
    push(*ed->make_, 0);
    shot(*ed, dir, "make-2-picked");
    ed->make_->make();  // two files from drums/: makes "drums.wav" in /tmp/BOOT/tmpl/sounds and loads it
    Thread::sleep(1500);
    shot(*ed, dir, "make-3-made");
    show(PluginEditor::V_MAIN);
    shot(*ed, dir, "main-1-sound");
    show(PluginEditor::V_SOUNDS);
    shot(*ed, dir, "sounds-5-after-make");
    show(PluginEditor::V_ABOUT);
    shot(*ed, dir, "about");
#endif
    delete ed;
    delete proc;
    return 0;
}
