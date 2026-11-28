// Counters of the host's frame calls (SSPApi.cpp, all Thrum instances together), shown in
// /tmp/thrum-state.txt for diagnostics.
#pragma once

#include <atomic>

struct ThrumFrameStats {
    std::atomic<int> calls{ 0 }, painted{ 0 }, overlays{ 0 };
};
inline ThrumFrameStats& thrumFrameStats() {
    static ThrumFrameStats s;
    return s;
}
