#include "frond/Grow.h"

#include <algorithm>
#include <cmath>

#include "frond/Engine.h"  // mixKey, kette::Rng

namespace frond {

namespace {
float clampf(float v, float lo, float hi) { return std::min(hi, std::max(lo, v)); }

enum Rule { R_SPLIT, R_MERGE, R_SWAP, R_SHIFT, R_ECHO, R_ADD, R_DROP, R_COUNT };
}  // namespace

int GrownBar::memoryFor(float gravity) {
    const float g = 1.0f - clampf(gravity, 0.0f, 1.0f);
    return 1 + int(std::lround(g * g * 31.0f));  // gravity 0.3: 16 bars, 0.5: 9, 1: 1
}

int GrownBar::alloc(int n) {
    if (used_ + n > kCells) return -1;
    const int at = used_;
    used_ += n;
    for (int i = 0; i < n; ++i) cells_[size_t(at + i)] = Cell{};
    return at;
}

void GrownBar::split(int cell, int n, uint8_t otherHits[5]) {
    const int first = alloc(n);
    if (first < 0) return;
    Cell& c = cells_[size_t(cell)];
    cells_[size_t(first)].hits = c.hits;  // the first part keeps the hit and its push
    cells_[size_t(first)].shift = c.shift;
    for (int k = 1; k < n; ++k) cells_[size_t(first + k)].hits = otherHits[k];
    c.hits = 0;
    c.shift = 0.0f;
    c.n = uint8_t(n);
    c.first = uint16_t(first);
}

// The theme as a tree: a beat with only its first 16th is one cell; else halves, else 16ths.
void GrownBar::theme(const std::array<uint8_t, kGrowSteps>& t) {
    used_ = 0;
    alloc(4);
    for (int b = 0; b < 4; ++b) {
        const uint8_t* s = &t[size_t(4 * b)];
        cells_[size_t(b)].hits = s[0];
        if (!(s[1] | s[2] | s[3])) continue;
        uint8_t halves[5] = { 0, s[2], 0, 0, 0 };
        split(b, 2, halves);
        for (int h = 0; h < 2; ++h) {
            if (!s[2 * h + 1]) continue;
            uint8_t q[5] = { 0, s[2 * h + 1], 0, 0, 0 };
            split(cells_[size_t(b)].first + h, 2, q);
        }
    }
}

GrownBar::Found GrownBar::leafAt(double pos) const {
    Found f;
    pos = std::clamp(pos, 0.0, double(kGrowSteps) - 1e-9);
    int beat = std::min(3, int(pos / 4.0));
    f.cell = beat;
    f.start = 4.0 * beat;
    f.len = 4.0;
    while (cells_[size_t(f.cell)].n) {
        const Cell& c = cells_[size_t(f.cell)];
        const double part = f.len / c.n;
        const int k = std::clamp(int((pos - f.start) / part), 0, int(c.n) - 1);
        f.parent = f.cell;
        f.cell = c.first + k;
        f.start += k * part;
        f.len = part;
        ++f.depth;
    }
    return f;
}

int GrownBar::copyTree(int from, bool mirror) {
    const int to = alloc(1);
    if (to < 0) return -1;
    const Cell src = cells_[size_t(from)];
    cells_[size_t(to)] = src;
    if (!src.n) {
        if (mirror) cells_[size_t(to)].shift = -src.shift;
        return to;
    }
    const int first = alloc(src.n);
    if (first < 0) {  // out of cells: keep it a leaf with the first part's hits
        cells_[size_t(to)].n = 0;
        cells_[size_t(to)].hits = cells_[size_t(src.first)].hits;
        return to;
    }
    cells_[size_t(to)].first = uint16_t(first);
    for (int k = 0; k < src.n; ++k) {
        const int child = copyTree(src.first + (mirror ? src.n - 1 - k : k), mirror);
        if (child >= 0) cells_[size_t(first + k)] = cells_[size_t(child)];
    }
    return to;
}

bool GrownBar::copyBeat(int from, int to, bool mirror) {
    const int c = copyTree(from, mirror);
    if (c < 0) return false;
    cells_[size_t(to)] = cells_[size_t(c)];
    return true;
}

void GrownBar::place(int step, uint8_t bits) {
    for (int guard = 0; guard < 4; ++guard) {
        Found f = leafAt(step + 1e-6);
        if (std::fabs(f.start - step) < 1e-6 || f.depth >= kMaxDepth) {
            Cell& c = cells_[size_t(f.cell)];
            c.hits |= bits;
            c.shift = 0.0f;
            return;
        }
        uint8_t none[5] = {};
        split(f.cell, 2, none);  // halve until a cell starts on the step
    }
}

void GrownBar::collect() {
    leafCount_ = 0;
    struct Item {
        int cell;
        double start, len;
        int depth;
    };
    Item stack[64];
    int top = 0;
    for (int b = 3; b >= 0; --b) stack[top++] = { b, 4.0 * b, 4.0, 0 };
    while (top > 0) {
        const Item it = stack[--top];
        const Cell& c = cells_[size_t(it.cell)];
        if (c.n) {
            const double part = it.len / c.n;
            for (int k = c.n - 1; k >= 0 && top < 64; --k) stack[top++] = { c.first + k, it.start + k * part, part, it.depth + 1 };
            continue;
        }
        if (!c.hits || leafCount_ >= kMaxGrowLeaves) continue;
        GrowLeaf& l = leaves_[size_t(leafCount_++)];
        l.pos = it.start;
        l.len = it.len;
        l.shift = double(c.shift) * it.len;
        l.hits = c.hits;
        l.depth = uint8_t(it.depth);
    }
}

void GrownBar::grow(const std::array<uint8_t, kGrowSteps>& t, const std::array<uint8_t, kGrowSteps>& anchors,
                    const GrowSettings& s, uint32_t seed, int64_t bar) {
    theme(t);
    memory_ = memoryFor(s.gravity);
    const float growth = clampf(s.growth, 0.0f, 8.0f), off = clampf(s.offGrid, 0.0f, 1.0f),
                dens = clampf(s.density, 0.0f, 1.0f);
    // rule weights: splits and merges keep the tree breathing, density tilts add against drop
    const float w[R_COUNT] = { 1.0f, 0.7f, 0.5f, 1.2f * off, 0.4f, 2.0f * dens, 2.0f * (1.0f - dens) };
    float total = 0.0f;
    for (float x : w) total += x;

    for (int64_t j = std::max<int64_t>(0, bar - memory_ + 1); j <= bar; ++j) {
        kette::Rng r;
        r.seed(mixKey(seed, uint32_t(j), 0x67726F77u));
        int n = int(growth);
        if (r.uniform() < growth - float(n)) ++n;
        for (int k = 0; k < n; ++k) {
            // the same six dice per rule, whatever the tree: a rule lands where it did last bar
            float u[6];
            for (float& x : u) x = r.uniform();
            float pick = u[0] * total;
            int rule = 0;
            while (rule < R_COUNT - 1 && pick >= w[rule]) pick -= w[rule++];
            const Found f = leafAt(double(u[1]) * kGrowSteps);
            Cell& c = cells_[size_t(f.cell)];
            switch (rule) {
                case R_SPLIT: {
                    if (f.depth >= kMaxDepth) break;
                    const int parts = u[2] < off * 0.7f ? (u[3] < 0.65f ? 3 : 5) : 2;
                    uint8_t other[5] = {};
                    for (int p = 1; p < parts; ++p) {
                        const float x = std::fmod(u[4] * 7.31f + float(p) * 0.618f, 1.0f);
                        other[p] = x < 0.35f ? CELL_GHOST : (x < 0.45f && (c.hits & CELL_KICK)) ? CELL_KICK : 0;
                    }
                    split(f.cell, parts, other);
                    break;
                }
                case R_MERGE: {
                    if (f.parent < 0) break;
                    Cell& p = cells_[size_t(f.parent)];
                    bool leaves = true;
                    for (int q = 0; q < p.n; ++q) leaves = leaves && !cells_[size_t(p.first + q)].n;
                    if (!leaves) break;
                    p.hits = cells_[size_t(p.first)].hits;
                    p.shift = cells_[size_t(p.first)].shift;
                    p.n = 0;
                    break;
                }
                case R_SWAP:
                    if (c.hits & CELL_GHOST) c.hits = uint8_t((c.hits & ~CELL_GHOST) | CELL_SNARE);
                    else if ((c.hits & CELL_SNARE) && u[2] < 0.3f) c.hits = uint8_t((c.hits & ~CELL_SNARE) | CELL_GHOST);
                    else if ((c.hits & (CELL_KICK | CELL_SNARE)) == CELL_KICK) c.hits = uint8_t((c.hits & ~CELL_KICK) | CELL_SNARE);
                    else if ((c.hits & (CELL_KICK | CELL_SNARE)) == CELL_SNARE) c.hits = uint8_t((c.hits & ~CELL_SNARE) | CELL_KICK);
                    break;
                case R_SHIFT:
                    if (c.hits) c.shift = clampf(c.shift + (u[2] * 2.0f - 1.0f) * off * 0.35f, -0.45f, 0.45f);
                    break;
                case R_ECHO: {
                    const int from = std::min(3, int(double(u[1]) * kGrowSteps / 4.0));
                    const int to = (from + 1 + std::min(2, int(u[2] * 3.0f))) % 4;
                    copyBeat(from, to, u[3] < 0.3f);
                    break;
                }
                case R_ADD:
                    if (!c.hits) c.hits = u[2] < 0.45f ? CELL_GHOST : u[2] < 0.75f ? CELL_KICK : CELL_SNARE;
                    break;
                case R_DROP: c.hits = 0; break;
                default: break;
            }
        }
    }
    for (int st = 0; st < kGrowSteps; ++st)
        if (anchors[size_t(st)]) place(st, anchors[size_t(st)]);
    collect();
}

}  // namespace frond
