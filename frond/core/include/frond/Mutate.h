// Mutate and undo. A mutation picks a new fractal seed and, with Mutate amount above zero, nudges
// the burst shape and effect chances by up to ±amount around where they are. The last kUndo
// states are kept so a good one is one press back. Not real-time code: the plugin runs it on its
// housekeeping thread and writes the result into its parameters.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace frond {

struct Genome {
    uint32_t seed = 1;
    uint32_t baseSeed = 1;  // the grown rhythm's and the clusters' dice (rolled only when asked)
    int split = 3;  // Split enum
    int depth = 4;
    float branch = 0.6f, lean = 0.0f, ratio = 3.0f;
    float crushChance = 0.25f, decimateChance = 0.15f, driveChance = 0.25f, filterChance = 0.5f;
    bool operator==(const Genome& o) const;
};

// newBaseSeed: also a new base seed (when the grown rhythm or clusters play)
Genome mutate(const Genome& g, float amount, uint32_t key, bool newBaseSeed = false);

class UndoStack {
public:
    static constexpr int kUndo = 8;
    void push(const Genome& g);  // drops the oldest when full
    bool pop(Genome& out);
    int size() const { return count_; }
    void clear() { count_ = 0; }
    // "seed,split,depth,branch,lean,ratio,c,d,v,f,base;..." oldest first, for the saved state
    std::string serialise() const;
    void deserialise(const std::string& s);

private:
    std::array<Genome, kUndo> ring_{};
    int head_ = 0, count_ = 0;  // head_: next write position
};

}  // namespace frond
