// A sampling profiler for a module's screen, inside the running plugin on the SSP (Dec 2026).
//
//   touch /tmp/<name>-uiprof     on the SSP, with the module's screen shown: for 20 s (or until
//                                the file is removed) the UI thread is sampled 1000 times per second
//                                of its own CPU time, then /tmp/<name>-uiprof.txt holds the samples
//                                (addresses) and the process's code mappings; the trigger is removed
//   tools/perf/uiprof.py <name> [host]   fetches it and prints where the screen's time goes
//                                (functions of the module's .so through its symbols, and libraries)
//
// Only the thread that draws the screen is sampled (a POSIX timer on that thread's CPU clock,
// delivered to it alone), so the audio threads are untouched. EditorGate calls frame() from
// renderToImage, on that thread. One module at a time: SIGPROF's handler is per process.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(__linux__) && defined(__arm__)
#include <csignal>
#include <ctime>
#include <pthread.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#define SSPKIT_UIPROF 1
#endif

#include <juce_core/juce_core.h>

namespace sspkit {

#ifdef SSPKIT_UIPROF
namespace uiprof {
constexpr int kMax = 1 << 16;
inline uintptr_t pcs[kMax];
inline std::atomic<int> count{ 0 };
inline int timer = 0;
// the kernel checks CPU timers once per tick (HZ, e.g. 100 a second), so one signal can stand for
// several expiries: their total (1 ms of CPU each) is the thread's CPU time
inline std::atomic<long> expiries{ 0 };
inline std::atomic<bool> on{ false };
inline std::atomic<bool> installed{ false };
// Stays installed once set: a SIGPROF still pending when a profile stops must never meet the
// default action (which ends the process: the SSP's host restarted, Dec 8 2026).
inline void onSignal(int, siginfo_t*, void* ctx) {
    if (!on.load(std::memory_order_relaxed)) return;
    const long over = syscall(__NR_timer_getoverrun, timer);
    expiries.fetch_add(1 + (over > 0 ? over : 0), std::memory_order_relaxed);
    const int i = count.load(std::memory_order_relaxed);
    if (i >= kMax) return;
    pcs[i] = uintptr_t(static_cast<ucontext_t*>(ctx)->uc_mcontext.arm_pc);
    count.store(i + 1, std::memory_order_relaxed);
}
}  // namespace uiprof
#endif

class UiProfiler {
public:
    // once per frame, on the thread that draws (cheap: looks for the trigger once a second)
    void frame(const char* name) {
#ifdef SSPKIT_UIPROF
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastCheck_ < 1000.0) return;
        lastCheck_ = now;
        const std::string trigger = std::string("/tmp/") + name + "-uiprof";
        const bool asked = exists(trigger);
        if (!running_) {
            if (asked) start(now);
        } else if (!asked || now - startMs_ > 20000.0) {
            stop();
            write(std::string("/tmp/") + name + "-uiprof.txt", now - startMs_);
            std::remove(trigger.c_str());
        }
#else
        (void)name;
#endif
    }

private:
#ifdef SSPKIT_UIPROF
    static bool exists(const std::string& path) {
        if (std::FILE* f = std::fopen(path.c_str(), "r")) {
            std::fclose(f);
            return true;
        }
        return false;
    }

    void start(double now) {
        clockid_t cid;
        if (pthread_getcpuclockid(pthread_self(), &cid) != 0) return;
        if (!uiprof::installed.load()) {
            struct sigaction sa {};
            sa.sa_sigaction = uiprof::onSignal;
            sa.sa_flags = SA_SIGINFO | SA_RESTART;
            sigemptyset(&sa.sa_mask);
            if (sigaction(SIGPROF, &sa, nullptr) != 0) return;
            uiprof::installed.store(true);
        }
        sigevent sev{};
        sev.sigev_notify = SIGEV_THREAD_ID;
        sev.sigev_signo = SIGPROF;
        sev._sigev_un._tid = int(syscall(SYS_gettid));
        // raw syscalls: glibc 2.32 keeps timer_create in librt, which the plugins don't link
        if (syscall(__NR_timer_create, cid, &sev, &timer_) != 0) return;
        uiprof::count.store(0, std::memory_order_relaxed);
        uiprof::expiries.store(0, std::memory_order_relaxed);
        uiprof::timer = timer_;
        uiprof::on.store(true);
        itimerspec its{};
        its.it_interval.tv_nsec = 1000000;  // 1 ms of this thread's CPU time
        its.it_value.tv_nsec = 1000000;
        syscall(__NR_timer_settime, timer_, 0, &its, nullptr);
        running_ = true;
        startMs_ = now;
    }

    void stop() {  // the handler stays: see uiprof::onSignal
        uiprof::on.store(false);
        syscall(__NR_timer_delete, timer_);
        running_ = false;
    }

    void write(const std::string& path, double ms) {
        std::FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "uiprof %.0f ms cpu %ld ms\n", ms, uiprof::expiries.load(std::memory_order_relaxed));
        if (std::FILE* m = std::fopen("/proc/self/maps", "r")) {  // code mappings: address -> file
            char line[512];
            while (std::fgets(line, sizeof(line), m))
                if (std::strstr(line, "r-xp")) std::fprintf(f, "map %s", line);
            std::fclose(m);
        }
        const int n = uiprof::count.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) std::fprintf(f, "%lx\n", (unsigned long)uiprof::pcs[i]);
        std::fclose(f);
    }

    bool running_ = false;
    double lastCheck_ = 0.0, startMs_ = 0.0;
    int timer_ = 0;
#endif
};

}  // namespace sspkit
