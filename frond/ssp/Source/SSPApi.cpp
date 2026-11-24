// Entry points the SSP host looks up in the .so. The descriptor colour is the module's colour in
// the SSP's module list. (Hypha's SSPApi.cpp also shows how to add an OpenGL ES drawing pass.)
#include "PluginProcessor.h"

#include "SSPApi.h"
#include "FrondGL.h"

#include <atomic>
#include <cstring>
#include <vector>

// The host asks for the editor image on every frame (~36 a second); TheTechnobear's framework then
// repaints the whole 1600 x 480 editor in software and copies it out (about 13-15 ms a frame on the
// SSP, the biggest cost of having the screen open). This wrapper repaints the full-screen editor at
// most every kMinFrameMs unless something changed; in between it copies the last image into the host's buffer (the SDK says
// the buffer is shared with other editors and not cleared, so it must always be written). The first
// frame after the screen opens is always painted. The GPU part (bursts, room) is drawn on every
// frame in draw(), which TheTechnobear's interface leaves empty (as in Hypha).
class GLEditorInterface : public SSPExtendedApi::PluginEditorInterface {
public:
    // The host asks ~18 times a second. Software repaints: right away after a button, an encoder or
    // a parameter change (MIDI, CV), otherwise at most every kMinFrameMs (the status text: bar, step, voices).
    static constexpr double kMinFrameMs = 100.0;

    explicit GLEditorInterface(Percussa::SSP::PluginEditorInterface* inner)
        : inner_(static_cast<SSPExtendedApi::PluginEditorInterface*>(inner)) {}
    void frameStart() override { inner_->frameStart(); }
    void visibilityChanged(bool b) override {
        inner_->visibilityChanged(b);
        frameStats().visCalls.fetch_add(1, std::memory_order_relaxed);
        if (b != visible_) force_ = true;
        visible_ = b;
    }
    void renderToImage(unsigned char* buffer, int width, int height) override {
        auto& st = frameStats();
        st.calls.fetch_add(1, std::memory_order_relaxed);
        const double now = juce::Time::getMillisecondCounterHiRes();
        auto* gl = dynamic_cast<GLDrawer*>(inner_->editorComponent());  // null: the compact UI
        const size_t bytes = size_t(width) * size_t(height) * 4;
        const bool same = width == lastW_ && height == lastH_ && last_.size() == bytes;
        if (gl && buffer && !force_ && same && now - lastRender_ < kMinFrameMs && !gl->changedSinceLastPaint()) {
            std::memcpy(buffer, last_.data(), bytes);  // the last image, ~1 ms
            shown_ = juce::Time::getMillisecondCounterHiRes();
            return;
        }
        if (force_) st.forced.fetch_add(1, std::memory_order_relaxed);
        st.painted.fetch_add(1, std::memory_order_relaxed);
        inner_->renderToImage(buffer, width, height);
        const double end = juce::Time::getMillisecondCounterHiRes();
        if (gl && buffer) {
            last_.resize(bytes);  // allocates only when the size changes
            std::memcpy(last_.data(), buffer, bytes);
        }
        lastRender_ = now;
        lastW_ = width, lastH_ = height;
        force_ = false;
        shown_ = end;  // measured after the paint, so a slow paint can't switch draw() off
        if (gl) gl->reportRender(float(end - now));
    }
    void draw(int width, int height) override {
        auto& st = frameStats();
        st.draws.fetch_add(1, std::memory_order_relaxed);
        // only while the editor is on screen (renderToImage is called just then)
        if (juce::Time::getMillisecondCounterHiRes() - shown_ > 500.0) return;
        if (auto* d = dynamic_cast<GLDrawer*>(inner_->editorComponent())) {
            st.passed.fetch_add(1, std::memory_order_relaxed);
            d->drawGL(width, height);
        }
    }
    juce::Component* editorComponent() override { return inner_->editorComponent(); }
    void poke() { force_ = true; }  // a button or encoder: paint the next frame

private:
    SSPExtendedApi::PluginEditorInterface* inner_;  // owned by SSP_PluginInterface
    std::vector<unsigned char> last_;               // the last painted image
    double lastRender_ = 0.0, shown_ = 0.0;
    int lastW_ = 0, lastH_ = 0;
    std::atomic<bool> force_{ true };
    bool visible_ = false;
};

class FrondPluginInterface : public SSP_PluginInterface {
public:
    using SSP_PluginInterface::SSP_PluginInterface;
    ~FrondPluginInterface() override { delete wrap_; }  // the base deletes the inner one
    void buttonPressed(int n, bool val) override {
        SSP_PluginInterface::buttonPressed(n, val);
        if (wrap_) wrap_->poke();
    }
    void encoderPressed(int n, bool val) override {
        SSP_PluginInterface::encoderPressed(n, val);
        if (wrap_) wrap_->poke();
    }
    void encoderTurned(int n, int val) override {
        SSP_PluginInterface::encoderTurned(n, val);
        if (wrap_) wrap_->poke();
    }
    Percussa::SSP::PluginEditorInterface* getEditor() override {
        if (!wrap_) wrap_ = new GLEditorInterface(SSP_PluginInterface::getEditor());
        return wrap_;
    }

private:
    GLEditorInterface* wrap_ = nullptr;
};

static const Colour kFrondColour(0xff9fd36a);  // keep in step with kColour in PluginEditor.cpp

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = kFrondColour.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new FrondPluginInterface(new PluginProcessor());
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = kFrondColour.getARGB();
    desc->supportCompactUI_ = true;  // PluginMiniEditor; set false if the plugin needs the full screen
    desc->categories_.push_back(CAT_OSCILLATOR);  // CAT_MODULATION, CAT_FX, CAT_OSCILLATOR, CAT_UTILITY, CAT_MIDI
    return desc;
}
