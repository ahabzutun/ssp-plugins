// A stand-in SSP module for testing statetap on a desktop: its state is a text, encoder 0 appends to it.
#include "../Percussa.h"
#include <cstring>
#include <string>
namespace SSP = Percussa::SSP;
struct Ed : SSP::PluginEditorInterface { int frames = 0; void frameStart() override { frames++; } };
struct Fake : SSP::PluginInterface {
    std::string state = "fresh";
    Ed ed;
    SSP::PluginEditorInterface* getEditor() override { return &ed; }
    void encoderTurned(int n, int v) override { state += char('a' + (n + v + 26) % 26); }
    void getState(void** b, size_t* n) override {
        auto* p = new char[state.size()];
        memcpy(p, state.data(), state.size());
        *b = p;
        *n = state.size();
    }
    void setState(void* b, size_t n) override { state.assign(static_cast<char*>(b), n); }
    void prepare(double, int) override {}
    void process(float**, int, int) override {}
};
extern "C" __attribute__((visibility("default"))) SSP::PluginDescriptor* createDescriptor() {
    auto* d = new SSP::PluginDescriptor; d->name = "fake"; d->uid = 42; return d;
}
extern "C" __attribute__((visibility("default"))) SSP::PluginInterface* createInstance() { return new Fake; }
extern "C" __attribute__((visibility("default"))) void getApiVersion(unsigned& a, unsigned& b) { a = 3; b = 5; }
