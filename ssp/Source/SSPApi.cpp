#include "PluginProcessor.h"

#include "SSPApi.h"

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
    return new SSP_PluginInterface(new PluginProcessor());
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
