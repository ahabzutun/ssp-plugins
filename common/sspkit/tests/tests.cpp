// sspkit tests for the parts without JUCE (HandOver, ShiftKeys, Housekeeper). Plain asserts.
// Also built with -fsanitize=address and -fsanitize=thread (see CMakeLists.txt).
#include "HandOver.h"
#include "Housekeeper.h"
#include "ListCursor.h"
#include "ShiftKeys.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

static int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);   \
            ++failures;                                                                  \
        }                                                                                \
    } while (0)

static std::atomic<int> alive{ 0 };
struct Thing {
    explicit Thing(int v) : value(v) { alive.fetch_add(1); }
    ~Thing() { alive.fetch_sub(1); }
    int value;
};

int main() {
    // ---- HandOver: single thread
    {
        sspkit::HandOver<Thing> h;
        int installed = -1;
        CHECK(!h.apply([&](Thing* t) { installed = t->value; }));
        h.offer(new Thing(1));
        h.offer(new Thing(2));  // replaces 1 before the audio thread saw it
        CHECK(alive.load() == 1);
        CHECK(h.apply([&](Thing* t) { installed = t->value; }) && installed == 2 && h.active()->value == 2);
        h.offer(new Thing(3));
        CHECK(h.apply([&](Thing* t) { installed = t->value; }) && installed == 3);
        CHECK(alive.load() == 2);  // 2 is parked, not freed by the audio thread
        h.offer(nullptr);          // the worker collects
        CHECK(alive.load() == 1);
        // many swaps: each offer frees what the audio thread parked since the last one
        for (int i = 0; i < 10; ++i) {
            h.offer(new Thing(10 + i));
            CHECK(h.apply([&](Thing* t) { installed = t->value; }) && installed == 10 + i);
        }
        h.offer(nullptr);
        CHECK(alive.load() == 1);
        h.setInitial(new Thing(9));
        CHECK(alive.load() == 1 && h.active()->value == 9);
    }
    CHECK(alive.load() == 0);

    // ---- HandOver: worker vs audio thread; ASan / TSan catch double frees, use after free, races
    {
        sspkit::HandOver<Thing> h;
        std::atomic<bool> done{ false };
        std::atomic<long> swaps{ 0 };
        long sum = 0;
        std::thread audio([&] {
            while (!done.load()) {
                if (h.apply([&](Thing* t) { sum += t->value; })) swaps.fetch_add(1);
                if (Thing* t = h.active()) sum += t->value * 0;  // the engine reads the active one
            }
            if (h.apply([&](Thing* t) { sum += t->value; })) swaps.fetch_add(1);  // the last offer
        });
        for (int i = 0; i < 20000; ++i) {
            h.offer(new Thing(1));
            if (i % 64 == 0) std::this_thread::yield();
        }
        done.store(true);
        audio.join();
        CHECK(swaps.load() > 0 && sum == swaps.load());
        h.offer(nullptr);
        std::printf("handover stress: %ld swaps, %d alive after the last collect (active + leaked)\n", swaps.load(),
                    alive.load());
        CHECK(alive.load() >= 1);
    }
    std::printf("handover stress: %d leaked by design (full retire slots under load)\n", alive.load());

    // ---- ShiftKeys
    {
        sspkit::ShiftKeys s;
        CHECK(!s.right(true, 10.0) && s.right(false, 10.2));                         // a lone press + release acts
        CHECK(!s.left(true, 20.0) && !s.right(true, 20.1));                          // both down ...
        CHECK(!s.right(false, 20.3) && !s.left(false, 20.4));                        // ... neither release acts
        CHECK(!s.left(true, 30.0) && !s.left(false, 36.0));                          // held past kHoldS: no act
        CHECK(!s.left(false, 40.0));                                                // a release without a press
        CHECK(!s.right(true, 50.0) && !s.left(true, 50.1) && !s.left(false, 50.2));  // left joins right's press
        CHECK(!s.right(false, 50.3));                                               // right was part of the pair
        CHECK(!s.right(true, 60.0) && s.right(false, 60.1));                        // and the pair is forgotten after
        CHECK(!s.left(true, 70.0) && !s.right(true, 76.0) && s.right(false, 76.1));  // left's press timed out
    }

    // ---- ListCursor
    {
        sspkit::ListCursor c;
        c.move(1, 0);  // empty list: nothing happens
        CHECK(c.selected == 0 && c.offset == 0);
        for (int i = 0; i < 12; ++i) c.move(1, 20);
        CHECK(c.selected == 12 && c.offset == 4);  // the selection stays in the last row
        c.move(-9, 20);
        CHECK(c.selected == 3 && c.offset == 3);
        c.move(-10, 20);
        CHECK(c.selected == 0 && c.offset == 0);
        c.move(100, 20);
        CHECK(c.selected == 19 && c.offset == 11);
        auto header = [](int i) { return i == 5; };
        c.centre(4);
        CHECK(c.selected == 4 && c.offset == 0);
        c.move(1, 20, header);  // steps over the header at 5
        CHECK(c.selected == 6);
        c.move(-1, 20, header);
        CHECK(c.selected == 4);
        c.centre(15);
        CHECK(c.offset == 11);
        c.keep(15, 10);  // the list got shorter: the last entry, scrolled up to it (top row)
        CHECK(c.selected == 9 && c.offset == 9);
        c.offset = 2;
        c.keep(7, 10);   // still in view: scroll kept
        CHECK(c.selected == 7 && c.offset == 2);
        c.offset = 0;
        c.keep(12, 20);  // out of view below: centred
        CHECK(c.selected == 12 && c.offset == 8);
        c.selected = 3, c.offset = 2;
        c.clamp(0);
        CHECK(c.selected == 0 && c.offset == 0);
    }

    // ---- Housekeeper: ticks, and stop() doesn't wait out the period
    {
        sspkit::Housekeeper k;
        std::atomic<unsigned> last{ 0 }, calls{ 0 };
        k.start(5, [&](unsigned t) {
            last.store(t);
            calls.fetch_add(1);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        k.stop();
        CHECK(calls.load() >= 3 && last.load() == calls.load());
        const unsigned after = calls.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(calls.load() == after);
        k.start(10000, [&](unsigned) { calls.fetch_add(1); });
        const auto t0 = std::chrono::steady_clock::now();
        k.stop();
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500));
        k.stop();  // twice is fine
    }

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("sspkit: all tests passed\n");
    return 0;
}
