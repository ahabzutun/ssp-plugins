// Warp: Veya's frequency curve, one for all four lanes.
//
// The curve lives on a log-log plane, 20 Hz .. 20 kHz on both axes. Its ends are pinned to the
// corners (20 Hz -> 20 Hz, 20 kHz -> 20 kHz); up to 8 points in between say where an input
// frequency goes (In -> Out). Between the points the curve is a straight line in log-log
// (Smooth 0) or a smooth cubic through them (Smooth 1). A curve may fold back: the output may fall
// as the input rises.
//
// After the curve, three global moves, in this order:
//   Warp   0..1   blends the curve with the straight line (0 = untouched, 1 = the curve);
//   Bend  -1..+1  squeezes (to half) or stretches (to double) the octaves around Pivot;
//   Shift  st     moves everything up or down, like a pitch input.
// Each point's Size (-1..+1, scaled by Warp) boosts the input spectrum around its In, up to +12 dB,
// or cuts it, down to a hole at -100 %.
//
// WarpTable is what the lanes read: the move as a ratio (octaves) over the input frequency, and a
// gain per FFT bin. Building it costs a few thousand flops; the engine does it only when a setting
// changes, not per block.
#pragma once

namespace veya {

constexpr int kMaxPoints = 8;

struct WarpPoint {
    float inHz = 1000.0f;
    float outHz = 1000.0f;
    float size = 0.0f;  // -1 .. +1
};

struct WarpSettings {
    WarpPoint points[kMaxPoints];
    int count = 0;           // points in use (0 = the straight line)
    float warp = 1.0f;       // 0 .. 1
    float shift = 0.0f;      // semitones
    float bend = 0.0f;       // -1 .. +1
    float pivotHz = 1000.0f;
    float smooth = 1.0f;     // 0 = straight segments .. 1 = smooth curve
    bool operator==(const WarpSettings& o) const;
    bool operator!=(const WarpSettings& o) const { return !(*this == o); }
};

// The curve alone (no Warp / Bend / Shift): output Hz for an input Hz. For the screen and tests.
float curveHz(const WarpSettings& w, float inHz);
// The whole map: output Hz for an input Hz.
float warpHz(const WarpSettings& w, float inHz);
// Gain of the Size bumps at an input frequency.
float warpGain(const WarpSettings& w, float inHz);

constexpr float kWarpLoHz = 20.0f;
constexpr int kWarpTable = 512;       // ratio samples over 20 Hz .. 20 kHz (about 51 per octave)
constexpr float kWarpOctaves = 9.965784f;  // log2(20000 / 20)

struct WarpTable {
    bool moves = false;   // false: every ratio is 0 (the lanes skip the warp)
    bool gains = false;   // false: every gain is 1
    float ratio[kWarpTable + 1] = {};  // octaves, at u = i / kWarpTable * kWarpOctaves above 20 Hz
    float gainU[kWarpTable + 1] = {};  // the Size gain on the same grid
    float* gain = nullptr;    // per FFT bin, bins + 1
    float* binPos = nullptr;  // each bin's place on the grid (fixed by the bin spacing)
    int bins = 0;

    WarpTable() = default;
    ~WarpTable();
    WarpTable(const WarpTable&) = delete;
    WarpTable& operator=(const WarpTable&) = delete;
    void prepare(float binHz, int bins);  // allocates; not on the audio thread

    // octaves to move a frequency u = log2(f / 20 Hz) by (clamped to the table's ends)
    float ratioAt(float u) const {
        float x = u * (float(kWarpTable) / kWarpOctaves);
        x = x < 0.0f ? 0.0f : x > float(kWarpTable) ? float(kWarpTable) : x;
        int i = int(x);
        if (i >= kWarpTable) i = kWarpTable - 1;
        const float fr = x - float(i);
        return ratio[i] + fr * (ratio[i + 1] - ratio[i]);
    }
    // cheap enough for the audio thread (about 10k flops, a few hundred exp); call on a change only
    void build(const WarpSettings& w);
};

}  // namespace veya
