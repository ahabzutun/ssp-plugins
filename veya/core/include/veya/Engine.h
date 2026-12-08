// Engine: Veya's four lanes with one shared tuning and settings. Lanes run only when active
// (their input patched); their frames are spread over the hop so a host block never carries all
// four inverse FFTs at once.
#pragma once

#include "veya/Lane.h"
#include "veya/Tuning.h"
#include "veya/Warp.h"

namespace veya {

constexpr int kLanes = 4;

struct Settings {
    float attraction = 1.0f;  // 0..2
    float mix = 1.0f;         // 0..1
    float focus = 0.0f;       // 0..1
    float ring = 0.2f;        // seconds
    int scale = 0;            // built-in tuning index
    int root = 0;             // 0 = C .. 11 = B
    Speed speed = kNormal;      // the SSP plugin offers Normal and Wide only (Tight costs ~20 % more)
    int overlap = 4;            // 4, or 2 = half the CPU
    float peakFloorDb = 70.0f;  // peaks are looked for down to this far under the loudest bin
    float edge = 1.0f;          // attack pass 0..1
    float sensitivity = 0.5f;   // 0..1
    float hold = 0.006f;        // seconds
    float fade = 0.025f;        // seconds
    WarpSettings warp;          // the curve (Warp.h); the default is the straight line
    int viewLane = 0;           // the lane the screen shows (Lane::viewIn / viewOut / ticks)
    // a tuning made outside (a file, a chord): used instead of scale / root while set, copied when
    // tuningId changes
    const Tuning* tuning = nullptr;
    uint32_t tuningId = 0;
    float glide = 0.0f;         // seconds
    float purity = 0.0f, time = 0.0f, energy = 0.0f;  // shaping, -1 .. +1 (the SSP plugin keeps time and
                                                      // energy at 0: together ~17 % of its CPU)
};

class Engine {
public:
    void prepare(float sampleRate);  // allocates; not on the audio thread
    void set(const Settings& s);     // cheap unless speed, scale or root changed
    void reset();

    // io[l]: lane l's samples, processed in place; inactive lanes are left alone
    void process(float* const* io, const bool* active, int n);

    int latency() const { return lanes_[0].latency(); }
    const Lane& lane(int l) const { return lanes_[l]; }
    const Tuning& tuning() const { return tuning_; }
    const WarpTable& warpTable() const { return warp_; }

private:
    void spread();
    Lane lanes_[kLanes];
    Settings s_;
    Tuning tuning_;
    LaneSettings ls_;
    WarpTable warp_;
    bool warpBuilt_ = false;
    uint32_t tuningGen_ = 1;
    bool custom_ = false;       // tuning_ came from Settings::tuning
    uint32_t customId_ = 0;
    bool wasActive_[kLanes] = {};
};

}  // namespace veya
