#include "PluginProcessor.h"

#include "SSPApi.h"
#include "CloudGL.h"

// The host draws each plugin's editor image, then calls draw() for its own OpenGL ES drawing.
// TheTechnobear's editor interface leaves draw() empty; this thin wrapper passes it on to the
// editor (if it is a GLDrawer), only in frames where the editor image was rendered.
class GLEditorInterface : public SSPExtendedApi::PluginEditorInterface {
public:
    explicit GLEditorInterface(Percussa::SSP::PluginEditorInterface* inner)
        : inner_(static_cast<SSPExtendedApi::PluginEditorInterface*>(inner)) {}
    void frameStart() override { inner_->frameStart(); }
    void visibilityChanged(bool b) override { inner_->visibilityChanged(b); }
    void renderToImage(unsigned char* buffer, int width, int height) override {
        inner_->renderToImage(buffer, width, height);
        rendered_ = true;
    }
    void draw(int width, int height) override {
        if (!rendered_) return;
        rendered_ = false;
        if (auto* d = dynamic_cast<GLDrawer*>(inner_->editorComponent())) d->drawGL(width, height);
    }
    juce::Component* editorComponent() override { return inner_->editorComponent(); }

private:
    SSPExtendedApi::PluginEditorInterface* inner_;  // owned by SSP_PluginInterface
    bool rendered_ = false;
};

class SchwarmPluginInterface : public SSP_PluginInterface {
public:
    using SSP_PluginInterface::SSP_PluginInterface;
    ~SchwarmPluginInterface() override { delete wrap_; }  // the base deletes the inner one
    Percussa::SSP::PluginEditorInterface* getEditor() override {
        if (!wrap_) wrap_ = new GLEditorInterface(SSP_PluginInterface::getEditor());
        return wrap_;
    }

private:
    GLEditorInterface* wrap_ = nullptr;
};

static const Colour kSchwarmColour(0xff4fb3bf);

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = kSchwarmColour.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new SchwarmPluginInterface(new PluginProcessor());
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = kSchwarmColour.getARGB();
    desc->supportCompactUI_ = false;  // the field needs the full screen
    desc->categories_.push_back(CAT_OSCILLATOR);
    return desc;
}
