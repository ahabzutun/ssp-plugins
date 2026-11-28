#include "kette/Engine.h"

#include <algorithm>
#include <cmath>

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

const char* startName(int s) {
    static const char* n[] = { "pattern", "off", "bar", "half", "beats", "offbeats", "thirds", "8ths" };
    return s >= 0 && s < START_COUNT ? n[s] : "?";
}

const char* rollName(int r) {
    static const char* n[] = { "-", "roll", "flam", "burst", "accel", "rit", "stutter", "triplet" };
    return r >= 0 && r < ROLL_COUNT ? n[r] : "?";
}

const char* pauseName(int k) {
    static const char* n[] = { "cut", "hold", "throw", "stop", "rush", "half" };
    return k >= 0 && k < PAUSE_KINDS ? n[k] : "-";
}

uint16_t startBits(int start, uint16_t pattern) {
    switch (start) {
        case START_OFF: return 0;
        case START_BAR: return 0x0001;
        case START_HALF: return 0x0101;
        case START_BEATS: return 0x1111;
        case START_OFFBEATS: return 0x4444;
        case START_THIRDS: return 0x1249;  // 1, 4, 7, 10, 13: every third 16th
        case START_EIGHTHS: return 0x5555;
        default: return pattern;
    }
}

void Engine::reset() {
    for (auto& ring : pending_) ring.fill(Slot{});
    external_.fill(0.0f);
    ringPos_ = 0;
    step_ = 0;
    bar_ = 0;
    pauseKind_ = PAUSE_NONE;
    pauseLeft_ = 0;
    paused_ = PAUSE_NONE;
    lastPaused_ = false;
    sincePause_ = 1 << 20;
    restartWait_ = -1;
    forced_ = false;
    events_ = {};
}

void Engine::fire(int box, float velocity) {
    if (box < 0 || box >= kBoxes) return;
    external_[box] = std::max(external_[box], std::clamp(velocity, 0.0f, 1.0f));
}

int Engine::fireNow(int box, float velocity, bool nextStep, Hit* out) {
    if (box < 0 || box >= kBoxes) return 0;
    const float vel0 = std::clamp(velocity, 0.0f, 1.0f);
    int count = 0;
    out[count++] = Hit{ static_cast<uint8_t>(box), vel0, 0 };
    if (pauseLeft_ > 0 && pauseKind_ == PAUSE_HOLD) return count;  // a hold: the chain is frozen

    // the slot of the step it belongs to: ringPos_ is the step about to come
    const int ring = kMaxDelay + 1;
    const int base = nextStep ? ringPos_ : (ringPos_ + ring - 1) % ring;
    const float density = std::clamp(globals.density, 0.0f, 2.0f);
    const int flood = std::max(globals.flood, 0);
    int flight = flood > 0 ? inFlight() : 0;

    // breadth first as in step(): delay-0 wires sound now too, each box at most once
    std::array<float, kBoxes> due{};
    std::array<uint8_t, kBoxes> hops{};
    std::array<bool, kBoxes> fired{};
    std::array<int, kBoxes> queue{};
    int head = 0, tail = 0;
    due[size_t(box)] = vel0;
    fired[size_t(box)] = true;
    queue[tail++] = box;
    while (head < tail) {
        const int src = queue[head++];
        const float v0 = due[size_t(src)];
        if (src != box) out[count++] = Hit{ static_cast<uint8_t>(src), v0, hops[size_t(src)] };
        if (hops[size_t(src)] >= kMaxHops) continue;
        const uint8_t nextHops = static_cast<uint8_t>(hops[size_t(src)] + 1);
        const BoxSettings& bs = globals.boxes[size_t(src)];
        float p[kBoxes], sum = 0.0f;
        bool pass[kBoxes];
        for (int dst = 0; dst < kBoxes; ++dst) {
            const Wire& w = graph.wires[src][dst];
            p[dst] = w.on ? std::clamp(w.prob * density, 0.0f, 1.0f) : 0.0f;
            pass[dst] = w.on && outsideRng_.uniform() < p[dst];
            sum += p[dst];
        }
        if (bs.mode == MODE_PICK) {
            const float pick = outsideRng_.uniform(), scale = sum > 1.0f ? 1.0f / sum : 1.0f;
            float acc = 0.0f;
            int chosen = -1;
            for (int dst = 0; dst < kBoxes && chosen < 0; ++dst) {
                acc += p[dst] * scale;
                if (p[dst] > 0.0f && pick < acc) chosen = dst;
            }
            for (int dst = 0; dst < kBoxes; ++dst) pass[dst] = dst == chosen;
        }
        for (int dst = 0; dst < kBoxes; ++dst) {
            if (!pass[dst]) continue;
            const Wire& w = graph.wires[src][dst];
            const float v = v0 * w.velocity;
            if (v < kMinVelocity) continue;
            const int delay = std::clamp(w.delay, 0, kMaxDelay);
            if (delay == 0) {
                if (fired[size_t(dst)]) continue;
                fired[size_t(dst)] = true;
                due[size_t(dst)] = v;
                hops[size_t(dst)] = nextHops;
                queue[tail++] = dst;
            } else {
                Slot& s = pending_[(base + delay) % ring][dst];
                if (s.velocity <= 0.0f) {
                    if (flood > 0 && flight >= flood) continue;
                    ++flight;
                }
                keepLouder(s, v, nextHops);
            }
        }
    }
    return count;
}

void Engine::pauseNow(int kind, int steps) {
    forced_ = true;
    forcedKind_ = kind;
    forcedSteps_ = steps;
}

uint32_t Engine::loopBar() const {
    return globals.lockBars > 0 ? bar_ % static_cast<uint32_t>(globals.lockBars) : bar_;
}

int Engine::inFlight() const {
    int n = 0;
    for (const auto& ring : pending_)
        for (const auto& s : ring) n += s.velocity > 0.0f;
    return n;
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
    pauseRng_.seed(hashSeed(globals.masterSeed ^ 0x5EEDu, loopBar()));
    // Always draw all 64 offsets, so chaos = 0 and chaos > 0 consume the same dice.
    for (auto& row : chaosOffset_)
        for (auto& o : row) o = (rng_.uniform() * 2.0f - 1.0f) * globals.chaos;
}

int Engine::pickPauseKind() {
    float total = 0.0f;
    for (float w : globals.pauseMix) total += std::max(w, 0.0f);
    const float r = pauseRng_.uniform() * total;
    if (total <= 0.0f) return PAUSE_NONE;
    float acc = 0.0f;
    for (int k = 0; k < PAUSE_KINDS; ++k) {
        acc += std::max(globals.pauseMix[size_t(k)], 0.0f);
        if (r < acc) return k;
    }
    return PAUSE_KINDS - 1;
}

int Engine::pickPauseLength() {
    static const int lens[] = { 2, 3, 4, 6, 8, 12, 16 };
    const int maxLen = std::clamp(globals.pauseMax, 1, 16);
    int n = 0;
    while (n < 7 && lens[n] <= maxLen) ++n;
    const float r = pauseRng_.uniform();
    int len = n == 0 ? maxLen : lens[std::min(int(r * float(n)), n - 1)];
    if (globals.pauses > 0.7f) len = int(std::lround(float(len) * (1.0f + (globals.pauses - 0.7f) / 0.3f)));
    return std::clamp(len, 1, 32);
}

void Engine::startPause(int kind, int steps) {
    if (kind < 0 || kind >= PAUSE_KINDS || steps <= 0) return;
    pauseKind_ = kind;
    pauseLeft_ = steps;
    sincePause_ = 0;
    events_.pauseStarted = int8_t(kind);
    events_.pauseLength = steps;
}

int Engine::step(Hit* out) {
    events_ = {};
    if (step_ == 0 && !(pauseLeft_ > 0 && pauseKind_ == PAUSE_HOLD)) beginBar();

    // a pause asked for from outside starts on this step
    if (forced_) {
        forced_ = false;
        if (pauseLeft_ == 0) {
            const int kind = forcedKind_ >= 0 && forcedKind_ < PAUSE_KINDS ? forcedKind_ : pickPauseKind();
            startPause(kind, forcedSteps_ > 0 ? forcedSteps_ : pickPauseLength());
        }
    }
    // the pause clock: this step is paused if steps are left; hold freezes everything
    const bool pausedNow = pauseLeft_ > 0;
    if (pausedNow) {
        --pauseLeft_;
        if (pauseKind_ == PAUSE_HOLD) {
            paused_ = PAUSE_HOLD;
            lastPaused_ = true;
            external_.fill(0.0f);  // fires during a hold are lost, like the hits
            return 0;
        }
    } else {
        ++sincePause_;
    }
    events_.returned = lastPaused_ && !pausedNow;
    lastPaused_ = pausedNow;
    paused_ = pausedNow ? pauseKind_ : PAUSE_NONE;

    // 1. Collect what is due on this step.
    std::array<Slot, kBoxes> due = pending_[ringPos_];
    pending_[ringPos_].fill(Slot{});
    for (int b = 0; b < kBoxes; ++b) {
        if (globals.pattern && (startBits(globals.boxes[size_t(b)].start, graph.seeds[b]) & (1u << step_)))
            keepLouder(due[b], 1.0f, 0);
        if (external_[b] > 0.0f) keepLouder(due[b], external_[b], 0);
    }
    external_.fill(0.0f);
    // the beat comes back: maybe with a hard hit
    const float returnRoll = pauseRng_.uniform();
    if (events_.returned && returnRoll < globals.returnChance)
        for (int b = 0; b < kBoxes; ++b)
            if (globals.returnBoxes & (1u << b)) keepLouder(due[b], 1.0f, 0);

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
    const int flood = std::max(globals.flood, 0);
    int flight = flood > 0 ? inFlight() : 0;
    const float pauseChance = std::clamp(globals.pauses, 0.0f, 1.0f) * 0.1f;  // per hit
    bool pauseStarts = false;
    int count = 0;

    while (head < tail) {
        const int src = queue[head++];
        const Slot hit = due[src];
        const BoxSettings& box = globals.boxes[size_t(src)];
        fired[src] = true;
        Hit h{ static_cast<uint8_t>(src), hit.velocity, hit.hops };
        const float rollDie = rng_.uniform();
        if (rollDie < box.rollChance && box.rollType > ROLL_NONE && box.rollType < ROLL_COUNT) h.roll = box.rollType;
        out[count++] = h;

        const float pauseDie = pauseRng_.uniform();
        if (!pausedNow && !pauseStarts && pauseChance > 0.0f && sincePause_ >= globals.pauseGap && pauseDie < pauseChance)
            pauseStarts = true;

        const float pickDie = rng_.uniform();
        if (hit.hops >= kMaxHops) continue;
        const uint8_t nextHops = static_cast<uint8_t>(hit.hops + 1);

        // Draw every die even when the probability is 0 or 1, so editing one wire
        // does not shift the dice of all the others.
        float p[kBoxes], slipRoll[kBoxes], slipDir[kBoxes];
        bool pass[kBoxes];
        float sum = 0.0f;
        for (int dst = 0; dst < kBoxes; ++dst) {
            const Wire& w = graph.wires[src][dst];
            const float roll = rng_.uniform();
            slipRoll[dst] = rng_.uniform();
            slipDir[dst] = rng_.uniform();
            p[dst] = w.on ? std::clamp((w.prob + chaosOffset_[src][dst]) * density, 0.0f, 1.0f) : 0.0f;
            pass[dst] = w.on && roll < p[dst];
            sum += p[dst];
        }
        if (box.mode == MODE_PICK) {  // one wire: the dice land on one of them, or on nothing
            const float scale = sum > 1.0f ? 1.0f / sum : 1.0f;
            float acc = 0.0f;
            int chosen = -1;
            for (int dst = 0; dst < kBoxes && chosen < 0; ++dst) {
                acc += p[dst] * scale;
                if (p[dst] > 0.0f && pickDie < acc) chosen = dst;
            }
            for (int dst = 0; dst < kBoxes; ++dst) pass[dst] = dst == chosen;
        }

        for (int dst = 0; dst < kBoxes; ++dst) {
            if (!pass[dst]) continue;
            const Wire& w = graph.wires[src][dst];
            const float v = hit.velocity * w.velocity;
            if (v < kMinVelocity) continue;

            int delay = std::clamp(w.delay, 0, kMaxDelay);
            if (slipRoll[dst] < slipChance) delay = std::clamp(delay + (slipDir[dst] < 0.5f ? -1 : 1), 0, kMaxDelay);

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
                Slot& s = pending_[(ringPos_ + delay) % (kMaxDelay + 1)][dst];
                if (s.velocity <= 0.0f) {
                    if (flood > 0 && flight >= flood) continue;  // too many pulses in flight
                    ++flight;
                }
                keepLouder(s, v, nextHops);
            }
        }
    }

    if (pauseStarts) {
        const int kind = pickPauseKind();
        if (kind != PAUSE_NONE) startPause(kind, pickPauseLength());
    }

    // when the chain dies: light the start box again after a rest
    if (globals.restart == 0 || !globals.pattern || count > 0 || inFlight() > 0) {
        restartWait_ = -1;
    } else {
        const float restDie = pauseRng_.uniform();
        if (restartWait_ < 0) {
            static const int rests[] = { 1, 2, 3, 5 };
            restartWait_ = globals.restart > 0 ? globals.restart : rests[std::min(int(restDie * 4.0f), 3)];
        }
        if (--restartWait_ <= 0) {
            fire(std::clamp(globals.startBox, 0, kBoxes - 1), 1.0f);  // lands on the next step
            restartWait_ = -1;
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
