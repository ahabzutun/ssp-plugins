// trip-stress: the engine with real threads, as in the plugin: an audio thread rendering at about
// real-time pace while the cursor jumps around, a worker thread filling the rings from the card
// and swapping in new streams (pack changes), a UI thread reading the screen atomics.
// Build it with -fsanitize=thread or address to find races.
//   trip-stress <pack-dir> [seconds] [speed]   speed given: the cursor stays still, render times are
//                                              reported (avg / peak per block, wall and thread CPU)
#include <atomic>
#include <chrono>
#include <ctime>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "trip/Engine.h"
#include "trip/Pack.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: trip-stress <pack-dir> [seconds]\n");
        return 1;
    }
    const std::string dir = argv[1];
    const double seconds = argc > 2 ? std::atof(argv[2]) : 30.0;
    const float fixedSpeed = argc > 3 ? float(std::atof(argv[3])) : 0.0f;
    trip::Pack pack;
    std::string err;
    if (!trip::readPack(dir, pack, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    trip::Engine e;
    e.prepare(48000.0f);
    std::atomic<bool> quit{false};
    std::atomic<uint64_t> blocks{0};

    std::thread worker([&] {
#if defined(__linux__)
        setpriority(PRIO_PROCESS, int(syscall(SYS_gettid)), 10);  // as the plugin's worker
#endif
        kette::Rng dice;
        dice.seed(5);
        auto offerAll = [&] {
            for (int k = 0; k < trip::kSlots; ++k) {
                const auto& slot = pack.slots[size_t(k)];
                std::unique_ptr<trip::SlotStream> s;
                if (!slot.empty()) {
                    std::string er;
                    s = trip::openSlot(dir, slot, int64_t(dice.next() % 100000u), er);
                }
                // keep trying while the slot is busy fading (as the plugin's pack job does)
                while (!quit.load() && !e.offer(k, s.get())) {
                    e.service();
                    e.collect();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                (void)s.release();
            }
        };
        offerAll();
        auto last = std::chrono::steady_clock::now();
        while (!quit.load()) {
            e.service();
            e.collect();
            if (std::chrono::steady_clock::now() - last > std::chrono::seconds(3)) {  // a pack change
                offerAll();
                last = std::chrono::steady_clock::now();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    std::thread ui([&] {
        float sink = 0.0f;
        while (!quit.load()) {
            for (int k = 0; k < trip::kSlots; ++k)
                sink += e.slotLevel(k) + e.slotPhase(k) + e.slotAngle(k) + float(e.slotFilled(k));
            sink += e.cursorX() + e.cursorY() + e.rotation() + float(e.underruns());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        std::printf("ui done (%g)\n", double(sink > 0.0f));
    });

    std::thread audio([&] {
        kette::Rng r;
        r.seed(9);
        std::vector<float> o[4];
        for (auto& v : o) v.assign(128, 0.0f);
        float* p[4] = {o[0].data(), o[1].data(), o[2].data(), o[3].data()};
        trip::Settings s;
        const auto t0 = std::chrono::steady_clock::now();
        uint64_t n = 0;
        double wallSum = 0.0, wallPeak = 0.0, cpuSum = 0.0;
        auto cpuNow = [] {
            timespec t{};
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
            return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
        };
        if (fixedSpeed > 0.0f) {
            s.x = 0.4f;
            s.y = 0.4f;
            s.speed = fixedSpeed;
            e.set(s);
        }
        while (!quit.load()) {
            if (fixedSpeed <= 0.0f && n % 20 == 0) {  // every ~50 ms: the cursor moves, sometimes far, sometimes a nudge
                if (r.uniform() < 0.5f) {
                    s.x = r.uniform();
                    s.y = r.uniform();
                } else {
                    s.x = std::min(1.0f, std::max(0.0f, s.x + (r.uniform() - 0.5f) * 0.05f));
                }
                s.glide = r.uniform() < 0.3f ? 0.0f : r.uniform() * 2.0f;
                s.spread = r.uniform() < 0.5f ? 0.0f : r.uniform();
                s.wander = r.uniform() < 0.7f ? 0.0f : r.uniform();
                s.rear = r.uniform();
                s.speed = 0.25f + 1.75f * r.uniform();
                s.rotate = (r.uniform() - 0.5f) * 0.2f;
                if (r.uniform() < 0.05f) e.scatter();
                e.set(s);
            }
            const auto w0 = std::chrono::steady_clock::now();
            const double c0 = cpuNow();
            e.render(p, 128);
            const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
            cpuSum += cpuNow() - c0;
            if (n > 1000) {  // after the slots have faded in
                wallSum += wall;
                wallPeak = std::max(wallPeak, wall);
            }
            ++n;
            blocks.store(n);
            // stay near real time so the worker is a realistic match (128 samples = 2.67 ms)
            // real time when measuring, else 2x real time
            const auto due = t0 + std::chrono::microseconds(int64_t(n * 2667 / (fixedSpeed > 0.0f ? 1 : 2)));
            std::this_thread::sleep_until(due);
        }
        if (fixedSpeed > 0.0f && n > 1000) {
            const double block = 128.0 / 48000.0;
            std::printf("speed %.2f: render wall avg %.1f %% peak %.1f %% of a block, thread cpu avg %.1f %%\n",
                        double(fixedSpeed), 100.0 * wallSum / double(n - 1000) / block, 100.0 * wallPeak / block,
                        100.0 * cpuSum / double(n) / block);
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(int64_t(seconds * 1000)));
    quit.store(true);
    audio.join();
    worker.join();
    ui.join();
    std::printf("stress: %llu blocks (%.0f s of audio), underruns %u\n", (unsigned long long)blocks.load(),
                double(blocks.load()) * 128.0 / 48000.0, e.underruns());
    return 0;
}
