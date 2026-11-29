#include "PluginProcessor.h"

#include "SSPApi.h"
#include "EditorGate.h"  // after SSPApi.h

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createDescriptor() {
    auto desc = SSP_createDescriptor();
    desc->colour = Colours::orange.getARGB();
    return desc;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginInterface* createInstance() {
#ifdef JUCE_DEBUG
    ScopedJuceInitialiser_GUI juceInitialiser_;
#endif
    return new sspkit::GatedPluginInterface(new PluginProcessor(), { "surge" });
}

// TheTechnobear API extensions (compact UI, categories)
extern "C" __attribute__((visibility("default"))) bool apiExtensions() {
    return true;
}

extern "C" __attribute__((visibility("default"))) Percussa::SSP::PluginDescriptor* createExtendedDescriptor() {
    auto desc = new SSPExtendedApi::PluginDescriptor;
    SSP_defaultDescriptor(desc);
    desc->colour = Colours::orange.getARGB();
    desc->supportCompactUI_ = true;
    desc->categories_.push_back(CAT_OSCILLATOR);
    return desc;
}
