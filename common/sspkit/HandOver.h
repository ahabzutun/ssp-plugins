// Hands big things (kits, packs, maps) from a worker thread to the audio thread without locks,
// allocation or freeing on the audio thread:
//
//   worker:  offer(next)  - frees what the audio thread handed back, then publishes next
//                           (an earlier offer the audio thread never picked up is freed)
//   audio:   apply(fn)    - takes a published one, calls fn(it) so the engine switches to it,
//                           then parks the old one in a retire slot for the worker to free
//
// All four slots full (several loads while the audio thread stalled): the old one is leaked rather
// than freed or waited for. Plain C++, no JUCE.
#pragma once

#include <atomic>

namespace sspkit {

template <class T, int kSlots = 4>
class HandOver {
public:
    HandOver() = default;
    HandOver(const HandOver&) = delete;
    HandOver& operator=(const HandOver&) = delete;
    ~HandOver() {  // the audio thread has stopped
        delete pending_.exchange(nullptr);
        for (auto& r : retired_) delete r.exchange(nullptr);
        delete active_;
    }

    // Worker thread. next == nullptr: only free what came back.
    void offer(T* next) {
        collect();
        if (next) delete pending_.exchange(next, std::memory_order_acq_rel);
    }
    void collect() {
        for (auto& r : retired_) delete r.exchange(nullptr, std::memory_order_acq_rel);
    }
    // Worker thread: as collect(), but each one the audio thread handed back is shown to before(t)
    // first (it is no longer in use: read what you need from it).
    template <class Before>
    void collect(Before&& before) {
        for (auto& r : retired_)
            if (T* t = r.exchange(nullptr, std::memory_order_acq_rel)) {
                before(t);
                delete t;
            }
    }

    // Audio thread. install(T*) must leave nothing reading the old one. True when it switched.
    template <class Install>
    bool apply(Install&& install) {
        T* next = pending_.exchange(nullptr, std::memory_order_acq_rel);
        if (!next) return false;
        install(next);
        T* old = active_;
        active_ = next;
        if (old) retire(old);
        return true;
    }

    // Audio thread (or before audio runs): what is installed now.
    T* active() const { return active_; }

    // Before the audio thread runs (constructor): install t directly.
    void setInitial(T* t) {
        delete active_;
        active_ = t;
    }

private:
    void retire(T* old) {
        for (auto& r : retired_) {
            T* expected = nullptr;
            if (r.compare_exchange_strong(expected, old, std::memory_order_acq_rel)) return;
        }
        // leak rather than block or free here
    }

    std::atomic<T*> pending_{ nullptr };
    std::atomic<T*> retired_[kSlots] = {};
    T* active_ = nullptr;  // audio thread only
};

}  // namespace sspkit
