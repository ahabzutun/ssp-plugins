// Grown rhythm: Frond's kick and snare bar as a tree that rewrites itself.
//
// A bar is four beats. Each beat is a cell that holds hits (kick, snare, ghost) or is split into
// 2, 3 or 5 smaller cells, down to three levels. The theme (the bar the Euclidean controls make)
// is turned into such a tree, then rewritten by small rules: split, merge, swap, shift, echo,
// add, drop. Each rule acts at a position in the bar (not at a cell number), so a rule lands on
// the same place whatever happened elsewhere.
//
// Bar b plays the theme rewritten by the rules of bars b-K+1 .. b (Growth rules each, rolled from
// that bar's own dice). Consecutive bars share all but one bar's rules: they are related, and
// still never quite the same. K, the memory, comes from Gravity: high gravity forgets quickly
// and stays near the theme, low gravity remembers up to 32 bars and wanders far. Everything is a
// function of (seed, bar), so Lock (which loops bar numbers) loops grown bars exactly.
//
// Plain C++17, fixed memory, no allocation.
#pragma once

#include <array>
#include <cstdint>

namespace frond {

enum CellHit : uint8_t { CELL_KICK = 1, CELL_SNARE = 2, CELL_GHOST = 4 };

struct GrowSettings {
    float growth = 0.0f;   // rules per bar, 0..8 (fractions: a rule with that chance)
    float gravity = 0.3f;  // 0..1: memory of 32 bars (0) .. 1 bar (1)
    float offGrid = 0.3f;  // 0..1: odd splits (3, 5) and hits pushed off their place
    float density = 0.5f;  // 0..1: dropping hits wins (0) .. adding wins (1)
};

// A cell that holds hits, as it plays.
struct GrowLeaf {
    double pos = 0.0;    // in steps from the bar's start, where the cell starts (0 .. 16)
    double len = 0.0;    // the cell's length in steps
    double shift = 0.0;  // in steps: early (-) or late (+)
    uint8_t hits = 0;    // CellHit bits
    uint8_t depth = 0;   // 0 = a whole beat, 1, 2, 3 = split cells
};

constexpr int kGrowSteps = 16;  // a bar of 16ths
constexpr int kMaxGrowLeaves = 96;

class GrownBar {
public:
    // theme: CellHit bits per 16th of this bar; anchors: the bits that must stay (on their step,
    // unshifted). Rebuilds the bar from scratch.
    void grow(const std::array<uint8_t, kGrowSteps>& theme, const std::array<uint8_t, kGrowSteps>& anchors,
              const GrowSettings& s, uint32_t seed, int64_t bar);

    int leafCount() const { return leafCount_; }
    const GrowLeaf& leaf(int i) const { return leaves_[size_t(i)]; }
    int memory() const { return memory_; }  // K: the bars whose rules shaped this one

    static int memoryFor(float gravity);

private:
    struct Cell {
        uint8_t hits = 0;
        uint8_t n = 0;       // children, 0 = a leaf
        uint16_t first = 0;  // first child
        float shift = 0.0f;  // a leaf's push, in its own lengths (-0.45 .. 0.45)
    };
    struct Found {
        int cell = -1, parent = -1;
        double start = 0.0, len = 0.0;
        int depth = 0;
    };
    static constexpr int kCells = 384;
    static constexpr int kMaxDepth = 3;

    void theme(const std::array<uint8_t, kGrowSteps>& t);
    Found leafAt(double pos) const;
    int alloc(int n);
    void split(int cell, int n, uint8_t otherHits[5]);
    bool copyBeat(int from, int to, bool mirror);
    int copyTree(int from, bool mirror);  // returns the copy's cell, -1 if out of cells
    void place(int step, uint8_t bits);   // a leaf that starts on `step` gets `bits`, unshifted
    void collect();

    std::array<Cell, kCells> cells_{};
    int used_ = 0;
    std::array<GrowLeaf, kMaxGrowLeaves> leaves_{};
    int leafCount_ = 0;
    int memory_ = 1;
};

}  // namespace frond
