// A sampling profiler for a module's screen, inside the running plugin on the SSP (Dec 2026).
//
//   touch /tmp/<name>-uiprof     on the SSP, with the module's screen shown: for 20 s (or until
//                                the file is removed) the UI thread is sampled every millisecond of
//                                its own CPU time, then /tmp/<name>-uiprof.txt holds the samples
//                                (addresses) and the process's code mappings; the trigger is removed
//   tools/perf/uiprof.py <name> [host]   fetches it and prints where the screen's time goes
//                                (functions of the module's .so through its symbols, and libraries)
//
// Only the thread that draws the screen is sampled: a perf event on that thread's task clock
// (perf_event_open, as the desktop tools' counters), whose samples the kernel writes into a ring
// buffer that is read when the profile stops. No signals: a first version used SIGPROF and a
// POSIX timer, and the SSP's host was restarted twice while profiles ran (Dec 8 2026).
// EditorGate calls frame() from renderToImage, on that thread.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#define SSPKIT_UIPROF 1
#endif

#include <juce_core/juce_core.h>

namespace sspkit {

class UiProfiler {
public:
    ~UiProfiler() {
#ifdef SSPKIT_UIPROF
        close();
#endif
    }

    // once per frame, on the thread that draws (cheap: looks for the trigger once a second)
    void frame(const char* name) {
#ifdef SSPKIT_UIPROF
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastCheck_ < 1000.0) return;
        lastCheck_ = now;
        const std::string trigger = std::string("/tmp/") + name + "-uiprof";
        const bool asked = exists(trigger);
        if (fd_ < 0) {
            if (asked) start(now, trigger);
        } else if (!asked || now - startMs_ > 20000.0) {
            ioctl(fd_, PERF_EVENT_IOC_DISABLE, 0);
            write(std::string("/tmp/") + name + "-uiprof.txt", now - startMs_);
            close();
            std::remove(trigger.c_str());
        }
#else
        (void)name;
#endif
    }

private:
#ifdef SSPKIT_UIPROF
    static constexpr size_t kPages = 256;  // ring buffer: 1 MB, ~20 s of 16-byte samples at 1 kHz

    static bool exists(const std::string& path) {
        if (std::FILE* f = std::fopen(path.c_str(), "r")) {
            std::fclose(f);
            return true;
        }
        return false;
    }

    void start(double now, const std::string& trigger) {
        perf_event_attr a{};
        a.size = sizeof(a);
        a.type = PERF_TYPE_SOFTWARE;
        a.config = PERF_COUNT_SW_TASK_CLOCK;  // this thread's CPU time (an hrtimer: not tick-bound)
        a.sample_period = 1000000;            // ns: a sample per ms of CPU
        a.sample_type = PERF_SAMPLE_IP;
        a.disabled = 1;
        a.exclude_kernel = 1;
        a.exclude_hv = 1;
        const int tid = int(syscall(SYS_gettid));
        fd_ = int(syscall(__NR_perf_event_open, &a, tid, -1, -1, 0));
        if (fd_ < 0) {
            std::remove(trigger.c_str());  // not possible here: don't try again every second
            return;
        }
        page_ = size_t(sysconf(_SC_PAGESIZE));
        map_ = mmap(nullptr, (kPages + 1) * page_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (map_ == MAP_FAILED) {
            map_ = nullptr;
            close();
            std::remove(trigger.c_str());
            return;
        }
        ioctl(fd_, PERF_EVENT_IOC_RESET, 0);
        ioctl(fd_, PERF_EVENT_IOC_ENABLE, 0);
        startMs_ = now;
    }

    void close() {
        if (map_) munmap(map_, (kPages + 1) * page_);
        map_ = nullptr;
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }

    void write(const std::string& path, double ms) {
        uint64_t cpuNs = 0;  // the event's count: the thread's CPU time while enabled
        if (::read(fd_, &cpuNs, sizeof(cpuNs)) != ssize_t(sizeof(cpuNs))) cpuNs = 0;
        std::FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "uiprof %.0f ms cpu %llu ms\n", ms, (unsigned long long)(cpuNs / 1000000));
        if (std::FILE* m = std::fopen("/proc/self/maps", "r")) {  // code mappings: address -> file
            char line[512];
            while (std::fgets(line, sizeof(line), m))
                if (std::strstr(line, "r-xp")) std::fprintf(f, "map %s", line);
            std::fclose(m);
        }
        // the ring: records of a header and (for samples) the address; read up to data_head
        auto* meta = static_cast<perf_event_mmap_page*>(map_);
        const uint64_t head = __atomic_load_n(&meta->data_head, __ATOMIC_ACQUIRE);
        const uint64_t size = kPages * page_;
        const unsigned char* data = static_cast<const unsigned char*>(map_) + page_;
        uint64_t tail = head > size ? head - size : 0;  // the oldest still in the ring
        unsigned long lost = 0;
        auto copy = [&](uint64_t pos, void* dst, size_t n) {
            for (size_t i = 0; i < n; ++i) static_cast<unsigned char*>(dst)[i] = data[(pos + i) % size];
        };
        while (tail + sizeof(perf_event_header) <= head) {
            perf_event_header h;
            copy(tail, &h, sizeof(h));
            if (h.size < sizeof(h) || tail + h.size > head) break;
            if (h.type == PERF_RECORD_SAMPLE && h.size >= sizeof(h) + 8) {
                uint64_t ip = 0;
                copy(tail + sizeof(h), &ip, 8);
                std::fprintf(f, "%lx\n", (unsigned long)ip);
            } else if (h.type == PERF_RECORD_LOST) {
                ++lost;
            }
            tail += h.size;
        }
        if (lost) std::fprintf(f, "# lost %lu\n", lost);
        std::fclose(f);
    }

    int fd_ = -1;
    void* map_ = nullptr;
    size_t page_ = 4096;
    double lastCheck_ = 0.0, startMs_ = 0.0;
#endif
};

}  // namespace sspkit
