// Trip engine: 16 looping field recordings on a 4x4 grid, an X/Y morph through them, a quad room,
// then on the master a multimode filter and the digital degrade (Degrade.h), then the level.
//
// Plain C++17: no JUCE, no SSP code, so the same engine runs on the SSP, in the desktop tests
// and in the offline renderer.
//
// Threads:
//   audio:  set() once per block, render(). No allocation, no locks, no file I/O.
//   worker: offer() new slot streams (a pack load), service() to fill the rings from the card,
//           collect() to delete what the audio thread has let go. service() and collect() must
//           run on the same thread.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng, Surge's deterministic xorshift dice
#include "trip/Degrade.h"
#include "trip/Dsp.h"
#include "trip/Stream.h"

namespace trip {

struct Settings {
    // page 1: morph
    float x = 0.0f, y = 0.0f;    // 0..1 over the grid
    float spread = 0.0f;         // 0..1
    float glide = 0.5f;          // seconds for the cursor to (nearly) arrive
    // page 2: loops
    float speed = 1.0f;          // 0.25..2, tape speed
    float drift = 0.3f;          // 0..1: per-slot speed offsets up to ±0.5 %
    float wander = 0.0f;         // 0 = off .. 1 = a jump every few seconds
    float level = 1.0f;          // output gain
    // page 3: room
    float rotate = 0.0f;         // turns per second, ±0.5 (free mode)
    float width = 0.5f;          // 0..1: stereo pair 0..180 degrees apart
    float rear = 0.3f;           // 0..1: the offset copy behind you
    // page 4: filter
    bool filterOn = true;
    float mode = 0.0f;           // 0..3: LP, BP, HP, notch
    float cutoff = 1.0f;         // 0..1 -> 20 Hz .. 20 kHz, exponential
    float res = 0.0f;            // 0..1
    float drive = 0.0f;          // 0..1
    // page 5: degrade (after the filter)
    DegradeSettings degrade;
    uint32_t seed = 1;           // drift offsets and wander dice
};

class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // ---- audio thread
    void prepare(float sampleRate);
    void set(const Settings& s);
    void render(float* const* out, int n);  // writes kOuts channels (FL, FR, RL, RR), replaces
    void scatter();                         // every slot wanders now (SCATTER button / trigger)
    void setRotation(float degrees);        // jump the room's rotation (sync to a clock later)

    // ---- worker thread
    // Hands slot a new stream (the engine owns it from now on); the slot crossfades to it over 2 s.
    // nullptr fades the slot out to empty. False when the slot is still busy with the previous
    // one: try again a little later.
    bool offer(int slot, SlotStream* stream);
    int service();   // fills the rings: frames read from the card
    void collect();  // deletes streams the audio thread has retired

    // ---- any thread (UI)
    float slotLevel(int s) const { return slots_[size_t(s)].uiLevel.load(std::memory_order_relaxed); }
    float slotPhase(int s) const { return slots_[size_t(s)].uiPhase.load(std::memory_order_relaxed); }
    bool slotFilled(int s) const { return slots_[size_t(s)].uiFilled.load(std::memory_order_relaxed); }
    float slotAngle(int s) const { return slots_[size_t(s)].uiAngle.load(std::memory_order_relaxed); }  // degrees, pack angle
    float slotDistance(int s) const { return slots_[size_t(s)].uiDistance.load(std::memory_order_relaxed); }
    float cursorX() const { return uiX_.load(std::memory_order_relaxed); }
    float cursorY() const { return uiY_.load(std::memory_order_relaxed); }
    float rotation() const { return uiRot_.load(std::memory_order_relaxed); }
    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    uint32_t packetsLost() const { return degrade_.framesLost(); }  // degrade frames concealed (diagnostics)

private:
    static constexpr int kControl = 32;  // control rate: every 32 samples

    struct Slot {
        std::atomic<SlotStream*> pending{nullptr};
        std::atomic<bool> clearReq{false};
        SlotStream* cur = nullptr;
        SlotStream* next = nullptr;      // fading in
        bool fading = false;             // cur -> next (next may be nullptr: fading out to empty)
        float deck = 0.0f;               // 0..1 progress of that fade
        std::atomic<SlotStream*> pubCur{nullptr}, pubNext{nullptr};  // for the worker's service()
        float morph = 0.0f;              // current morph gain (ramped)
        float drift = 0.0f;              // -1..1 from the seed
        std::atomic<float> uiLevel{0.0f}, uiPhase{0.0f}, uiAngle{0.0f}, uiDistance{0.3f};
        std::atomic<bool> uiFilled{false};
    };

    void reseed(uint32_t seed);
    void retire(SlotStream* s);
    void scheduleWander(SlotStream& st);
    void updateWander(SlotStream& st, int n);
    void playStream(SlotStream& st, float g0, float g1, double rate, int n);

    float sampleRate_ = 48000.0f;
    Settings settings_;
    uint32_t seed_ = 0;
    kette::Rng rng_;
    std::array<Slot, kSlots> slots_;

    // smoothed controls
    float x_ = 0.0f, y_ = 0.0f, spread_ = 0.0f, width_ = 0.5f, rear_ = 0.3f, speed_ = 1.0f, level_ = 1.0f;
    float cutoff_ = 1.0f, res_ = 0.0f, drive_ = 0.0f, mode_ = 0.0f, wet_ = 1.0f;
    float rot_ = 0.0f;  // degrees
    bool first_ = true;
    std::atomic<bool> scatterReq_{false};

    // the chunk being mixed: kOuts channels of up to kControl samples
    float mix_[kOuts][kControl] = {};
    Svf filters_[kOuts];
    Degrade degrade_;

    // audio -> worker: retired streams (single producer, single consumer)
    static constexpr int kRetire = 64;
    std::array<std::atomic<SlotStream*>, kRetire> retired_{};
    std::atomic<uint32_t> retireHead_{0}, retireTail_{0};

    std::atomic<float> uiX_{0.0f}, uiY_{0.0f}, uiRot_{0.0f};
    std::atomic<uint32_t> underruns_{0};
};

}  // namespace trip
