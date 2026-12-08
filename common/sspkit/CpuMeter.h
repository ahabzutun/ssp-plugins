// CPU meter for one plugin: the time its processBlock takes, as a share of the block's own
// duration (100% = the block took as long as the audio it made). The SSP's own meter shows the
// whole patch and jumps from block to block; this one shows this module alone, as an average over
// the last second and the highest single block of the last two seconds.
//
// Audio thread: CpuMeter::Scope s(meter, numSamples); at the top of processBlock.
// UI thread: meter.average(), meter.peak(), meter.idle(); or drawCpuMeter(g, meter, ...).
// Lock-free: the audio thread publishes a quarter-second summary through atomics.
// The same file is in every plugin of this repository (each plugin builds on its own).
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>

#include <juce_graphics/juce_graphics.h>

class CpuMeter {
public:
    using Clock = std::chrono::steady_clock;
    void prepare(double sampleRate) { sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0; }

    // times one processBlock (audio thread)
    struct Scope {
        Scope(CpuMeter& m, int samples) : m_(m), samples_(samples), t0_(Clock::now()) {}
        ~Scope() {
            const auto t1 = Clock::now();
            m_.add(std::chrono::duration<double>(t1 - t0_).count(), samples_);
            if (m_.tracing_.load(std::memory_order_acquire)) m_.record(t0_, t1);
        }
        CpuMeter& m_;
        int samples_;
        Clock::time_point t0_;
    };

    // UI thread
    float average() const { return avg_.load(std::memory_order_relaxed); }  // 0..1, last second
    float peak() const { return peak_.load(std::memory_order_relaxed); }    // 0..1, last two seconds
    bool idle() const {  // no audio blocks for half a second: the module isn't patched or running
        const unsigned s = seq_.load(std::memory_order_relaxed);
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (s != uiSeq_) uiSeq_ = s, uiSeen_ = now;
        return now - uiSeen_ > 500.0;
    }
    // running totals since start (any thread): time spent in processBlock, and audio made, in ns
    // (PerfDump.h: the difference between two readings is the exact load in between)
    uint64_t busyNanos() const { return busyNs_.load(std::memory_order_relaxed); }
    uint64_t audioNanos() const { return audioNs_.load(std::memory_order_relaxed); }

    // Chain trace (PerfDump.h, touch /tmp/ssp-chain): while on, every block's start and end on the
    // steady clock (ns, the same clock in every module), the first kTrace blocks (~21 s at 128).
    // Start / stop from a housekeeping thread; read only a while after stopTrace().
    static constexpr int kTrace = 8192;
    void startTrace() {
        if (!trace_) trace_.reset(new int64_t[2 * kTrace]);  // kept: the audio thread may still hold it
        traceN_.store(0, std::memory_order_relaxed);
        tracing_.store(true, std::memory_order_release);
    }
    void stopTrace() { tracing_.store(false, std::memory_order_release); }
    int traced() const { return std::min(traceN_.load(std::memory_order_acquire), kTrace); }
    int64_t traceStart(int i) const { return trace_[2 * i]; }
    int64_t traceEnd(int i) const { return trace_[2 * i + 1]; }

private:
    static constexpr int kAvgSlots = 4, kPeakSlots = 8;  // quarter seconds: 1 s average, 2 s peak
    static constexpr double kSlotS = 0.25;

    void add(double busy, int samples) {
        if (samples <= 0) return;
        const double span = double(samples) / sampleRate_;
        busyNs_.fetch_add(uint64_t(busy * 1e9), std::memory_order_relaxed);
        audioNs_.fetch_add(uint64_t(span * 1e9), std::memory_order_relaxed);
        busy_ += busy;
        span_ += span;
        blockPeak_ = std::max(blockPeak_, float(busy / span));
        if (span_ < kSlotS) return;
        avgSlot_[slot_ % kAvgSlots] = float(busy_ / span_);
        peakSlot_[slot_ % kPeakSlots] = blockPeak_;
        ++slot_;
        const int na = std::min(slot_, kAvgSlots), np = std::min(slot_, kPeakSlots);
        float a = 0.0f, p = 0.0f;
        for (int i = 0; i < na; ++i) a += avgSlot_[i];
        for (int i = 0; i < np; ++i) p = std::max(p, peakSlot_[i]);
        avg_.store(a / float(na), std::memory_order_relaxed);
        peak_.store(p, std::memory_order_relaxed);
        seq_.fetch_add(1, std::memory_order_relaxed);
        busy_ = span_ = 0.0;
        blockPeak_ = 0.0f;
    }

    void record(Clock::time_point t0, Clock::time_point t1) {  // audio thread
        const int i = traceN_.load(std::memory_order_relaxed);
        if (i >= kTrace) return;
        trace_[2 * i] = std::chrono::duration_cast<std::chrono::nanoseconds>(t0.time_since_epoch()).count();
        trace_[2 * i + 1] = std::chrono::duration_cast<std::chrono::nanoseconds>(t1.time_since_epoch()).count();
        traceN_.store(i + 1, std::memory_order_release);
    }

    double sampleRate_ = 48000.0;
    std::unique_ptr<int64_t[]> trace_;
    std::atomic<bool> tracing_{ false };
    std::atomic<int> traceN_{ 0 };
    double busy_ = 0.0, span_ = 0.0;  // audio thread only
    float blockPeak_ = 0.0f;
    float avgSlot_[kAvgSlots] = {}, peakSlot_[kPeakSlots] = {};
    int slot_ = 0;
    std::atomic<float> avg_{ 0.0f }, peak_{ 0.0f };
    std::atomic<unsigned> seq_{ 0 };
    std::atomic<uint64_t> busyNs_{ 0 }, audioNs_{ 0 };  // written by the audio thread only
    mutable unsigned uiSeq_ = 0;  // UI thread only
    mutable double uiSeen_ = 0.0;
};

// "CPU 3.2%  peak 9%" right-aligned in the SSP's title line (left of the version number); the
// peak turns orange from 50% and red from 80% of a block.
inline void drawCpuMeter(juce::Graphics& g, const CpuMeter& m, int right = 1490, int y = 6, int h = 30) {
    using namespace juce;
    static const Font font(FontOptions(Font::getDefaultMonospacedFontName(), 22.0f, Font::plain));
    g.setFont(font);
    const int w = 330;
    if (m.idle()) {
        g.setColour(Colours::grey);
        g.drawText("CPU idle", right - w, y, w, h, Justification::centredRight);
        return;
    }
    const float a = m.average() * 100.0f, p = m.peak() * 100.0f;
    // String(x, 0) prints every decimal in JUCE: whole numbers go through int
    const String avg = "CPU " + (a < 10.0f ? String(a, 1) : String(int(std::lround(a)))) + "%";
    const String pk = "  peak " + String(int(std::lround(p))) + "%";
    const int pw = GlyphArrangement::getStringWidthInt(font, pk);
    g.setColour(p >= 80.0f ? Colour(0xffff5a4a) : p >= 50.0f ? Colour(0xffffa040) : Colours::grey);
    g.drawText(pk, right - pw, y, pw, h, Justification::centredRight);
    g.setColour(Colours::lightgrey);
    g.drawText(avg, right - w, y, w - pw, h, Justification::centredRight);
}
