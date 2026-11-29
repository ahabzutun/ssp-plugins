// Entry points the SSP host looks up in the .so. The descriptor colour is the module's colour in
// the SSP's module list.
#include "PluginProcessor.h"

#include "PluginEditor.h"
#include "SSPApi.h"
#include "EditorGate.h"  // after SSPApi.h

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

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
    return new sspkit::GatedPluginInterface(new PluginProcessor(), { "thrum" });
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
