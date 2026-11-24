// Rough cost of one Spore voice: renders 20 s with all lanes sounding and reports the share of one
// core it took. Relative numbers only (this is the Mac, not the SSP's ARM chip).
//   spore-bench [count] [quad 0/1] [mod index 0..1]
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "spore/Engine.h"

int main(int argc, char** argv) {
    const int sr = 48000, block = 128, seconds = 20;
    spore::Settings s;
    s.count = argc > 1 ? std::atoi(argv[1]) : spore::kLanes;
    s.quad = argc > 2 ? std::atoi(argv[2]) != 0 : true;
    s.field = spore::Field::Orbit;
    s.speed = 0.2f;
    s.modIndex = argc > 3 ? float(std::atof(argv[3])) : 0.0f;
    spore::Map map = spore::makeHarmonicMap(55.0f, spore::kLanes, 4.0f);
    spore::Engine e;
    e.prepare(float(sr));
    e.set(s);
    e.setMap(&map);
    e.gate(true);
    std::vector<float> b0(block), b1(block), b2(block), b3(block);
    float* out[4] = {b0.data(), b1.data(), b2.data(), b3.data()};
    double sink = 0.0;
    const std::clock_t t0 = std::clock();  // CPU time: other programs on the same core don't count
    for (int pos = 0; pos < seconds * sr; pos += block) {
        e.render(out, block);
        sink += double(b0[0]);
    }
    const double took = double(std::clock() - t0) / CLOCKS_PER_SEC;
    std::printf("count %d, %s, mod %.1f: %.3f s for %d s of audio = %.2f%% of one core (%.0fx real time)%s\n",
                s.count, s.quad ? "quad" : "stereo", double(s.modIndex), took, seconds, 100.0 * took / seconds, seconds / took,
                sink == 12345.0 ? "!" : "");
    return 0;
}
