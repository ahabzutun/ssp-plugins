// Entry points the SSP host looks up in the .so. The descriptor colour is the module's colour in
// the SSP's module list. (Hypha's SSPApi.cpp also shows how to add an OpenGL ES drawing pass.)
#include "PluginProcessor.h"

#include "SSPApi.h"
#include "EditorGate.h"  // after SSPApi.h

static const Colour kSoraColour(0xff9fc8ff);  // keep in step with kColour in PluginEditor.cpp

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = kSoraColour.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new sspkit::GatedPluginInterface(new PluginProcessor(), { "sora" });
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = kSoraColour.getARGB();
    desc->supportCompactUI_ = true;  // PluginMiniEditor; set false if the plugin needs the full screen
    desc->categories_.push_back(CAT_FX);  // CAT_MODULATION, CAT_FX, CAT_OSCILLATOR, CAT_UTILITY, CAT_MIDI
    return desc;
}
