// schwarm-cloud: runs the engine for a while and draws the cloud, for previews and timing.
//
//   schwarm-cloud <pack-folder | synthetic> <out.ppm> [seconds] [yaw-deg] [tilt-deg] [depth] [frames] [w] [h]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "schwarm/Cloud.h"
#include "schwarm/Engine.h"
#include "schwarm/Pack.h"

using namespace schwarm;

static std::unique_ptr<Pack> synthetic(int n) {
    auto p = std::make_unique<Pack>();
    p->sampleRate = 48000;
    uint32_t r = 99;
    auto rnd = [&] {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return float(r >> 8) / 16777216.0f;
    };
    for (int i = 0; i < n; ++i) {
        Fragment f;
        f.start = uint32_t(p->audio.size());
        f.length = 24000;
        const float hz = 100.0f + 900.0f * rnd();
        for (uint32_t k = 0; k < f.length; ++k)
            p->audio.push_back(0.4f * std::sin(6.2831853f * hz * float(k) / 48000.0f) * std::exp(-float(k) / 9000.0f));
        f.feat = { rnd(), rnd(), rnd(), rnd(), 0.0f };
        f.homeX = 0.05f + 0.9f * rnd();
        f.homeY = 0.1f + 0.8f * rnd();
        p->fragments.push_back(f);
    }
    return p;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: schwarm-cloud <pack|synthetic> <out.ppm> [seconds] [yaw] [tilt] [depth] [frames] [w] [h]\n";
        return 2;
    }
    std::unique_ptr<Pack> pack;
    if (std::string(argv[1]) == "synthetic") pack = synthetic(128);
    else {
        std::string err;
        pack = loadPack(argv[1], err);
        if (!pack) {
            std::cerr << err << "\n";
            return 1;
        }
    }
    const float seconds = argc > 3 ? float(std::atof(argv[3])) : 6.0f;
    CloudView view;
    view.yaw = (argc > 4 ? float(std::atof(argv[4])) : 0.0f) * 0.0174533f;
    view.tilt = (argc > 5 ? float(std::atof(argv[5])) : 17.0f) * 0.0174533f;
    view.depth = argc > 6 ? float(std::atof(argv[6])) : 0.5f;
    const int frames = argc > 7 ? std::atoi(argv[7]) : 30;
    const int w = argc > 8 ? std::atoi(argv[8]) : 1500, h = argc > 9 ? std::atoi(argv[9]) : 332;

    Engine e;
    e.prepare(48000.0f);
    e.setPack(pack.get());
    e.params.depth = view.depth;
    e.params.autoOn = true;
    e.params.swell = 0.6f;
    e.params.stretch = 0.5f;
    e.params.borrow = 0.7f;
    e.params.attrX = 0.45f;
    e.params.attrY = 0.5f;
    e.params.radius = 0.12f;
    std::vector<float> L(64), R(64);
    const int step = 6000;  // 16ths at 120 bpm
    for (int s = 0; s < int(seconds * 48000.0f); s += 64) {
        if (s % step < 64) e.clockStep();
        if (s % 24000 < 64) e.touchPoint(0.9f);
        e.process(L.data(), R.data(), 64);
    }
    Snapshot snap;
    e.snapshot(snap);

    std::vector<uint32_t> px(size_t(w) * size_t(h));
    Cloud cloud;
    const auto t0 = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; ++f) cloud.render(snap, view, px.data(), w, h, w);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
    CloudGeometry geo;
    Cloud gcloud;
    gcloud.setGeometry(&geo);
    const auto t1 = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; ++f) gcloud.render(snap, view, nullptr, w, h, w);
    const double gms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() / frames;
    std::printf("%d particles, %d segments, pixels %.2f ms, geometry %.2f ms (%zu line vertices)\n", snap.n,
                cloud.segments(), ms, gms, geo.lines.size() / 6);

    std::ofstream o(argv[2], std::ios::binary);
    o << "P6\n" << w << " " << h << "\n255\n";
    for (uint32_t p : px) {
        const char c[3] = { char((p >> 16) & 0xff), char((p >> 8) & 0xff), char(p & 0xff) };
        o.write(c, 3);
    }
    return 0;
}
