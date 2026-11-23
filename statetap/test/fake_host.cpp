// Loads <dir>/fake.so (the wrapper) like the SSP does, runs frames, turns an encoder, saves / loads a
// preset; prints what it sees. Commands on stdin: "turn", "frames N", "save", "load", "desc", "state", "quit".
#include "../Percussa.h"
#include <dlfcn.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
namespace SSP = Percussa::SSP;
int main(int argc, char** argv) {
    void* h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { printf("dlopen: %s\n", dlerror()); return 1; }
    auto desc = (SSP::DescriptorFun)dlsym(h, SSP::createDescriptorName);
    auto make = (SSP::InstantiateFun)dlsym(h, SSP::createInstanceName);
    SSP::PluginDescriptor* d = desc();
    printf("desc %s uid %d\n", d->name.c_str(), d->uid);
    SSP::PluginInterface* p = make();
    SSP::PluginEditorInterface* e = p->getEditor();
    std::vector<char> preset;
    std::string cmd;
    while (std::cin >> cmd) {
        if (cmd == "turn") p->encoderTurned(0, 1);
        else if (cmd == "frames") { int n; std::cin >> n; for (int i = 0; i < n; i++) { e->frameStart(); usleep(10000); } }
        else if (cmd == "save") { void* b; size_t n; p->getState(&b, &n); preset.assign((char*)b, (char*)b + n);
                                  delete[] (char*)b; printf("saved %zu bytes, head %.4s\n", n, preset.data()); }
        else if (cmd == "load") { p->setState(preset.data(), preset.size()); printf("loaded\n"); }
        else if (cmd == "loadraw") { std::string s = "oldpreset"; p->setState(&s[0], s.size()); printf("loaded raw\n"); }
        else if (cmd == "state") { void* b; size_t n; p->getState(&b, &n);
                                   printf("state %.*s\n", int(n - 9), (char*)b + 9); delete[] (char*)b; }
        else if (cmd == "quit") break;
        fflush(stdout);
    }
    delete p;
    delete d;
    printf("bye\n");
}
