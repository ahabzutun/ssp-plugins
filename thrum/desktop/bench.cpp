// thrum-bench: how much of one core one Thrum instance needs, measured as thread CPU time (not wall
// time: on the SSP the shell shares a core with the host). Run it on the module:
//   cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=toolchain/xcSSP-appleclang.cmake
//   cmake --build build-arm --target thrum-bench
//   cat build-arm/thrum-bench | ssh root@ssp-wifi 'cat > /tmp/thrum-bench && chmod +x /tmp/thrum-bench && /tmp/thrum-bench'
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "thrum/Compressor.h"

static double threadSeconds() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 10.0;
    const int block = 128;
    std::printf("Thrum, one instance, %g s of noise per case, %d-sample blocks, all bands compressing\n",
                seconds, block);
    std::printf("%-6s %-5s %-5s %8s %10s\n", "rate", "bands", "det", "% core", "cyc/frame*");
    struct Case {
        int sr, bands;
        thrum::Detect det;
        bool key;
    };
    std::vector<Case> cases;
    for (int sr : { 48000, 96000, 192000 })
        for (int bands = 2; bands <= 4; ++bands)
            for (thrum::Detect det : { thrum::Detect::Peak, thrum::Detect::Rms }) cases.push_back({ sr, bands, det, false });
    for (int sr : { 48000, 96000 })
        for (int bands = 2; bands <= 4; ++bands) cases.push_back({ sr, bands, thrum::Detect::Peak, true });
    for (const Case& cs : cases) {
            {
                const int sr = cs.sr, bands = cs.bands;
                const thrum::Detect det = cs.det;
                thrum::Compressor c;
                c.prepare(float(sr));
                thrum::Settings s;
                s.bands = bands;
                s.detect = det;
                s.link = thrum::Link::FrontRear;
                s.linkAmount = 0.7f;  // the blend path: the most control work
                for (auto& b : s.band) b.thresholdDb = -30.0f;
                c.set(s);
                std::vector<float> buf[4], key(static_cast<size_t>(block));
                uint32_t r = 1;
                for (auto& v : buf) {
                    v.resize(size_t(block));
                }
                const long blocks = long(seconds * sr / block);
                double cpu = 0;
                for (long k = 0; k < blocks; ++k) {
                    for (auto& v : buf)
                        for (auto& x : v) {
                            r = r * 1664525u + 1013904223u;
                            x = 0.5f * (float(r >> 8) / 8388608.0f - 1.0f);
                        }
                    for (auto& x : key) {
                        r = r * 1664525u + 1013904223u;
                        x = 0.5f * (float(r >> 8) / 8388608.0f - 1.0f);
                    }
                    float* ch[4] = { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
                    const double t0 = threadSeconds();
                    c.process(ch, block, nullptr, cs.key ? key.data() : nullptr);
                    cpu += threadSeconds() - t0;
                }
                const double audio = double(blocks) * block / sr;
                const double pct = 100.0 * cpu / audio;
                const double cyc = cpu * 1.8e9 / (double(blocks) * block);
                std::printf("%-6d %-5d %-5s %7.2f%% %10.0f\n", sr, bands,
                            cs.key ? "key" : det == thrum::Detect::Peak ? "peak" : "rms", pct, cyc);
            }
    }
    std::printf("* cycles per sample frame (all 4 channels) if the core ran at 1.8 GHz (the SSP's A17)\n");
    return 0;
}
