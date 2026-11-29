// The plugin's own housekeeping thread. The SSP host runs no JUCE message loop (juce::Timer never
// fires), so every module runs one: release momentary buttons, mirror transport state, and every
// couple of seconds diagnostics and the MIDI reconnect (MidiByName.h).
//
//   house_.start(100, [this](unsigned tick) {
//       releaseTriggers();
//       if (tick % 20 == 0) housekeeping();  // every 2 s
//   });
//   ...
//   ~PluginProcessor(): stateLink_->stop(); house_.stop();  // before anything it uses goes away
//
// stop() wakes the thread at once (no waiting out the period) and joins it; fn is not called again
// once stop() has begun. Plain C++, no JUCE.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace sspkit {

class Housekeeper {
public:
    Housekeeper() = default;
    Housekeeper(const Housekeeper&) = delete;
    Housekeeper& operator=(const Housekeeper&) = delete;
    ~Housekeeper() { stop(); }

    // fn(tick) every periodMs, tick = 1, 2, 3 ...
    void start(int periodMs, std::function<void(unsigned)> fn) {
        stop();
        {
            std::lock_guard<std::mutex> l(m_);
            stop_ = false;
        }
        thread_ = std::thread([this, periodMs, fn = std::move(fn)] {
            unsigned tick = 0;
            std::unique_lock<std::mutex> l(m_);
            while (!cv_.wait_for(l, std::chrono::milliseconds(periodMs), [this] { return stop_; })) {
                l.unlock();
                fn(++tick);
                l.lock();
            }
        });
    }

    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
    }

private:
    std::thread thread_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;  // under m_
};

}  // namespace sspkit
