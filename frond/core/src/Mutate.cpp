#include "frond/Mutate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "frond/Engine.h"  // mixKey, kette::Rng

namespace frond {

bool Genome::operator==(const Genome& o) const {
    return seed == o.seed && baseSeed == o.baseSeed && split == o.split && depth == o.depth && branch == o.branch && lean == o.lean
           && ratio == o.ratio && crushChance == o.crushChance && decimateChance == o.decimateChance
           && driveChance == o.driveChance && filterChance == o.filterChance;
}

Genome mutate(const Genome& g, float amount, uint32_t key, bool newBaseSeed) {
    kette::Rng r;
    r.seed(mixKey(key, g.seed, 0x3077u));
    auto bi = [&] { return r.uniform() * 2.0f - 1.0f; };
    Genome m = g;
    m.seed = 1u + r.next() % 9999u;
    if (m.seed == g.seed) m.seed = m.seed % 9999u + 1u;
    if (newBaseSeed) {
        kette::Rng b;  // own dice: the rest of a mutation stays as it was
        b.seed(mixKey(key, g.baseSeed, 0xBA5Eu));
        m.baseSeed = 1u + b.next() % 9999u;
        if (m.baseSeed == g.baseSeed) m.baseSeed = m.baseSeed % 9999u + 1u;
    }
    const float a = std::clamp(amount, 0.0f, 1.0f);
    if (a <= 0.0f) return m;
    if (r.uniform() < 0.5f * a) m.split = int(r.next() % 4u);
    m.depth = std::clamp(g.depth + int(std::lround(bi() * 2.0f * a)), 1, kMaxDepth);
    m.branch = std::clamp(g.branch + bi() * 0.4f * a, 0.05f, 1.0f);
    m.lean = std::clamp(g.lean + bi() * 0.8f * a, -1.0f, 1.0f);
    m.ratio = std::clamp(g.ratio + bi() * 4.0f * a, 0.0f, 12.0f);
    for (float* c : { &m.crushChance, &m.decimateChance, &m.driveChance, &m.filterChance })
        *c = std::clamp(*c + bi() * 0.4f * a, 0.0f, 1.0f);
    return m;
}

void UndoStack::push(const Genome& g) {
    ring_[size_t(head_)] = g;
    head_ = (head_ + 1) % kUndo;
    count_ = std::min(count_ + 1, kUndo);
}

bool UndoStack::pop(Genome& out) {
    if (count_ == 0) return false;
    head_ = (head_ + kUndo - 1) % kUndo;
    out = ring_[size_t(head_)];
    --count_;
    return true;
}

std::string UndoStack::serialise() const {
    std::ostringstream o;
    for (int i = 0; i < count_; ++i) {
        const Genome& g = ring_[size_t((head_ - count_ + i + 2 * kUndo) % kUndo)];
        char buf[200];
        std::snprintf(buf, sizeof buf, "%u,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%u;", g.seed, g.split, g.depth,
                      double(g.branch), double(g.lean), double(g.ratio), double(g.crushChance),
                      double(g.decimateChance), double(g.driveChance), double(g.filterChance), g.baseSeed);
        o << buf;
    }
    return o.str();
}

void UndoStack::deserialise(const std::string& s) {
    clear();
    std::istringstream in(s);
    std::string item;
    while (std::getline(in, item, ';')) {
        Genome g;
        unsigned seed = 1, base = 0;
        const int n = std::sscanf(item.c_str(), "%u,%d,%d,%f,%f,%f,%f,%f,%f,%f,%u", &seed, &g.split, &g.depth, &g.branch,
                                  &g.lean, &g.ratio, &g.crushChance, &g.decimateChance, &g.driveChance,
                                  &g.filterChance, &base);
        if (n >= 10) {  // 10: saved before the base seed was kept (0: leave it as it is)
            g.seed = seed;
            g.baseSeed = n == 11 ? base : 0;
            push(g);
        }
    }
}

}  // namespace frond
