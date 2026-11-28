// Entry points the SSP host looks up in the .so. The descriptor colour is the module's colour in
// the SSP's module list.
#include "PluginProcessor.h"

#include "PluginEditor.h"
#include "SSPApi.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

// The host asks for the editor image ~17 times a second; TheTechnobear's framework then repaints
// the whole 1600 x 480 editor in software (12-15 ms a frame on the SSP: by far Thrum's biggest
// cost while its screen is open). This gate (Frond's) repaints the full-screen editor right away
// after a button, an encoder or a parameter change (MIDI, recall), otherwise at most every
// kMinFrameMs (the dB readouts). In between it copies the last image into the host's buffer: the
// buffer is shared with other editors and not cleared, so it must always be written.
// On every frame, painted or copied, the editor then writes the GR bars straight into the buffer
// (PluginEditor::overlay): smooth bars at the host's frame rate for well under a millisecond.
// (A GPU pass in draw(), as in Frond, ran without errors but never showed for Thrum.)
// The compact editor (TRAX / XMX) is not gated.
class GatedEditorInterface : public SSPExtendedApi::PluginEditorInterface {
public:
    static constexpr double kMinFrameMs = 250.0;

    explicit GatedEditorInterface(Percussa::SSP::PluginEditorInterface* inner)
        : inner_(static_cast<SSPExtendedApi::PluginEditorInterface*>(inner)) {}
    void frameStart() override { inner_->frameStart(); }
    void visibilityChanged(bool b) override {
        inner_->visibilityChanged(b);
        if (b != visible_) force_ = true;
        visible_ = b;
    }
    void renderToImage(unsigned char* buffer, int width, int height) override {
        thrumFrameStats().calls.fetch_add(1, std::memory_order_relaxed);
        const double now = juce::Time::getMillisecondCounterHiRes();
        auto* ed = editor();
        const size_t bytes = size_t(width) * size_t(height) * 4;
        const bool same = width == lastW_ && height == lastH_ && last_.size() == bytes;
        const bool changed = ed && ed->takeParamChange();
        if (ed && buffer && !force_ && same && now - lastRender_ < kMinFrameMs && !changed) {
            std::memcpy(buffer, last_.data(), bytes);  // the last image, ~1 ms
        } else {
            thrumFrameStats().painted.fetch_add(1, std::memory_order_relaxed);
            inner_->renderToImage(buffer, width, height);
            if (ed && buffer) {
                last_.resize(bytes);  // allocates only when the size changes
                std::memcpy(last_.data(), buffer, bytes);
            }
            lastRender_ = now;
            lastW_ = width, lastH_ = height;
            force_ = false;
        }
        if (ed) ed->overlay(buffer, width, height);
        snapshot(buffer, width, height);
    }
    void draw(int width, int height) override { inner_->draw(width, height); }
    juce::Component* editorComponent() override { return inner_->editorComponent(); }
    void poke() { force_ = true; }  // a button or encoder: paint the next frame

private:
    // From a shell on the SSP: touch /tmp/thrum-snap -> the next frame (bars included) goes to
    // /tmp/thrum-screen.raw (1600 x 480, B G R A) and the trigger is removed. Checked every 16th frame.
    void snapshot(const unsigned char* buffer, int width, int height) {
        if (!buffer || ++snapCount_ % 16 != 0) return;
        if (std::FILE* t = std::fopen("/tmp/thrum-snap", "r")) {
            std::fclose(t);
            std::remove("/tmp/thrum-snap");
            if (std::FILE* f = std::fopen("/tmp/thrum-screen.raw", "wb")) {
                std::fwrite(buffer, 1, size_t(width) * size_t(height) * 4, f);
                std::fclose(f);
            }
        }
    }
    unsigned snapCount_ = 0;
    PluginEditor* editor() {
        // the EditorHost hands out the plugin's editor (or the system editor, or the compact one)
        return dynamic_cast<PluginEditor*>(inner_->editorComponent());
    }
    SSPExtendedApi::PluginEditorInterface* inner_;  // owned by SSP_PluginInterface
    std::vector<unsigned char> last_;               // the last painted image (without the bars)
    double lastRender_ = 0.0;
    int lastW_ = 0, lastH_ = 0;
    std::atomic<bool> force_{ true };
    bool visible_ = false;
};

class ThrumPluginInterface : public SSP_PluginInterface {
public:
    using SSP_PluginInterface::SSP_PluginInterface;
    ~ThrumPluginInterface() override { delete wrap_; }  // the base deletes the inner one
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
        if (!wrap_) wrap_ = new GatedEditorInterface(SSP_PluginInterface::getEditor());
        return wrap_;
    }

private:
    GatedEditorInterface* wrap_ = nullptr;
};

static const Colour kThrumColour(0xffe0a050);  // keep in step with kColour in PluginEditor.cpp

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = kThrumColour.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new ThrumPluginInterface(new PluginProcessor());
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = kThrumColour.getARGB();
    desc->supportCompactUI_ = true;  // PluginMiniEditor in TRAX / XMX
    desc->categories_.push_back(CAT_FX);
    return desc;
}
