// Entry points the SSP host looks up in the .so. The descriptor colour is the module's colour in
// the SSP's module list.
#include "PluginProcessor.h"

#include "PluginEditor.h"
#include "SSPApi.h"

#include <atomic>
#include <cstring>
#include <vector>

// The host asks for the editor image ~18 times a second and TheTechnobear's framework repaints
// the whole 1600 x 480 editor in software each time (13-15 ms on the SSP, the biggest cost of
// having the screen open). As in Frond: repaint right away after a button or encoder, otherwise at
// most every kMinFrameMs (the grid, the cursor's glide, the room's turn), and in between copy the
// last image into the host's buffer (it is shared with other editors: always write it).
class ThrottledEditorInterface : public SSPExtendedApi::PluginEditorInterface {
public:
    static constexpr double kMinFrameMs = 100.0;

    explicit ThrottledEditorInterface(Percussa::SSP::PluginEditorInterface* inner)
        : inner_(static_cast<SSPExtendedApi::PluginEditorInterface*>(inner)) {}
    void frameStart() override { inner_->frameStart(); }
    void visibilityChanged(bool b) override {
        inner_->visibilityChanged(b);
        if (b != visible_) force_ = true;
        visible_ = b;
    }
    void renderToImage(unsigned char* buffer, int width, int height) override {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const bool full = dynamic_cast<PluginEditor*>(inner_->editorComponent()) != nullptr;  // not the compact UI
        const size_t bytes = size_t(width) * size_t(height) * 4;
        const bool same = width == lastW_ && height == lastH_ && last_.size() == bytes;
        if (full && buffer && !force_.load() && same && now - lastRender_ < kMinFrameMs) {
            std::memcpy(buffer, last_.data(), bytes);
            return;
        }
        inner_->renderToImage(buffer, width, height);
        if (full && buffer) {
            last_.resize(bytes);  // allocates only when the size changes
            std::memcpy(last_.data(), buffer, bytes);
            // diagnostics: touch /tmp/trip-snap -> the next painted frame goes to /tmp/trip-screen.raw
            // (width x height x 4 bytes, as the host's buffer), and the request file is removed
            if (now - lastSnapCheck_ > 500.0) {
                lastSnapCheck_ = now;
                const juce::File req("/tmp/trip-snap");
                if (req.existsAsFile()) {
                    juce::File("/tmp/trip-screen.raw").replaceWithData(last_.data(), last_.size());
                    req.deleteFile();
                }
            }
        }
        lastRender_ = now;
        lastW_ = width, lastH_ = height;
        force_ = false;
    }
    void draw(int width, int height) override { inner_->draw(width, height); }
    juce::Component* editorComponent() override { return inner_->editorComponent(); }
    void poke() { force_ = true; }  // a button or encoder: paint the next frame

private:
    SSPExtendedApi::PluginEditorInterface* inner_;  // owned by SSP_PluginInterface
    std::vector<unsigned char> last_;
    double lastRender_ = 0.0, lastSnapCheck_ = 0.0;
    int lastW_ = 0, lastH_ = 0;
    std::atomic<bool> force_{ true };
    bool visible_ = false;
};

class TripPluginInterface : public SSP_PluginInterface {
public:
    using SSP_PluginInterface::SSP_PluginInterface;
    ~TripPluginInterface() override { delete wrap_; }  // the base deletes the inner one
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
        if (!wrap_) wrap_ = new ThrottledEditorInterface(SSP_PluginInterface::getEditor());
        return wrap_;
    }

private:
    ThrottledEditorInterface* wrap_ = nullptr;
};

static const Colour kTripColour(0xff6fc3c8);  // keep in step with kColour in PluginEditor.cpp

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = kTripColour.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new TripPluginInterface(new PluginProcessor());
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = kTripColour.getARGB();
    desc->supportCompactUI_ = true;  // PluginMiniEditor in TRAX / XMX
    desc->categories_.push_back(CAT_OSCILLATOR);  // CAT_MODULATION, CAT_FX, CAT_OSCILLATOR, CAT_UTILITY, CAT_MIDI
    return desc;
}
