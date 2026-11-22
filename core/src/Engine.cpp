#include "kette/Engine.h"

#include <algorithm>

namespace kette {

// Mixes the master seed and the bar number into a well-spread 32-bit seed (murmur3 finaliser).
uint32_t hashSeed(uint32_t masterSeed, uint32_t bar) {
    uint32_t h = masterSeed ^ (bar * 0x9E3779B1u);
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

void Engine::reset() {
    for (auto& ring : pending_) ring.fill(Slot{});
    external_.fill(0.0f);
    ringPos_ = 0;
    step_ = 0;
    bar_ = 0;
}

void Engine::fire(int box, float velocity) {
    if (box < 0 || box >= kBoxes) return;
    external_[box] = std::max(external_[box], std::clamp(velocity, 0.0f, 1.0f));
}

uint32_t Engine::loopBar() const {
    return globals.lockBars > 0 ? bar_ % static_cast<uint32_t>(globals.lockBars) : bar_;
}

void Engine::reroll() {
    globals.masterSeed = hashSeed(globals.masterSeed, 0xC0FFEEu) | 1u;
}

void Engine::keepLouder(Slot& s, float velocity, uint8_t hops) {
    if (velocity > s.velocity) {
        s.velocity = velocity;
        s.hops = hops;
    }
}

// Every bar starts from a seed made of the master seed and the bar number.
// With lock on the bar number wraps, so the same dice come up again.
void Engine::beginBar() {
    rng_.seed(hashSeed(globals.masterSeed, loopBar()));
    // Always draw all 64 offsets, so chaos = 0 and chaos > 0 consume the same dice.
    for (auto& row : chaosOffset_)
        for (auto& o : row) o = (rng_.uniform() * 2.0f - 1.0f) * globals.chaos;
}

int Engine::step(Hit* out) {
    if (step_ == 0) beginBar();

    // 1. Collect what is due on this step.
    std::array<Slot, kBoxes> due = pending_[ringPos_];
    pending_[ringPos_].fill(Slot{});
    for (int b = 0; b < kBoxes; ++b) {
        if (graph.seeds[b] & (1u << step_)) keepLouder(due[b], 1.0f, 0);
        if (external_[b] > 0.0f) keepLouder(due[b], external_[b], 0);
    }
    external_.fill(0.0f);

    // 2-4. Fire due boxes, breadth first; delay-0 wires add to this same step.
    std::array<bool, kBoxes> fired{};
    std::array<int, kBoxes> queue{};
    std::array<bool, kBoxes> queued{};
    int head = 0, tail = 0;
    for (int b = 0; b < kBoxes; ++b) {
        if (due[b].velocity >= kMinVelocity) {
            queue[tail++] = b;
            queued[b] = true;
        }
    }

    const float density = std::clamp(globals.density, 0.0f, 2.0f);
    const float slipChance = std::clamp(globals.chaos, 0.0f, 1.0f) * 0.25f;
    int count = 0;

    while (head < tail) {
        const int src = queue[head++];
        const Slot hit = due[src];
        fired[src] = true;
        out[count++] = Hit{ static_cast<uint8_t>(src), hit.velocity, hit.hops };

        if (hit.hops >= kMaxHops) continue;
        const uint8_t nextHops = static_cast<uint8_t>(hit.hops + 1);

        for (int dst = 0; dst < kBoxes; ++dst) {
            const Wire& w = graph.wires[src][dst];
            if (!w.on) continue;
            // Draw every die even when the probability is 0 or 1, so editing one wire
            // does not shift the dice of all the others.
            const float roll = rng_.uniform();
            const float slipRoll = rng_.uniform();
            const float slipDir = rng_.uniform();

            const float p = std::clamp((w.prob + chaosOffset_[src][dst]) * density, 0.0f, 1.0f);
            if (roll >= p) continue;

            const float v = hit.velocity * w.velocity;
            if (v < kMinVelocity) continue;

            int delay = std::clamp(w.delay, 0, kMaxDelay);
            if (slipRoll < slipChance) delay = std::clamp(delay + (slipDir < 0.5f ? -1 : 1), 0, kMaxDelay);

            if (delay == 0) {
                if (fired[dst]) continue;  // a box fires at most once per step
                if (queued[dst]) {
                    keepLouder(due[dst], v, nextHops);  // still waiting in the queue: louder one wins
                } else {
                    due[dst] = Slot{ v, nextHops };
                    queue[tail++] = dst;
                    queued[dst] = true;
                }
            } else {
                keepLouder(pending_[(ringPos_ + delay) % (kMaxDelay + 1)][dst], v, nextHops);
            }
        }
    }

    ringPos_ = (ringPos_ + 1) % (kMaxDelay + 1);
    if (++step_ == kSteps) {
        step_ = 0;
        ++bar_;
    }
    return count;
}

}  // namespace kette
