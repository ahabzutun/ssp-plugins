// Performance numbers of every module, for a whole-SSP measurement (Dec 2026).
//
//   touch /tmp/ssp-perf     on the SSP: every module instance writes /tmp/perf-<name>-<id>.txt
//   rm /tmp/ssp-perf        stops it (the files stay until the next reboot)
//
// One line, running totals that are never reset, so a reader takes the difference of two readings:
//
//   <name> <id> <ms> audio <busy ns> <audio ns> peak <0..1> ui <frames> <repaints> <gl passes>
//       <paint us> <copy us> <overlay us> <gl us> <patch in us> <patch draw us> <patch out us>
// (the last three: FramePatch.h, part of the overlay time)
//
// ms: juce::Time::getMillisecondCounterHiRes() when written. audio: this instance's processBlock
// time and the audio it made (CpuMeter totals); peak: CpuMeter::peak() (slowest block, last 2 s).
// ui: this plugin's screen, counted by the repaint gate (EditorGate.h). The ui counters are one set
// per .so, so two instances of one module report the same ones; frames only rise while that
// module's screen is shown. Call writePerf() from the housekeeping thread (it rate-limits itself
// to one write a second and only looks for /tmp/ssp-perf once a second).
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "CpuMeter.h"
#include "GateClient.h"

namespace sspkit {

class PerfDump {
public:
    PerfDump(const char* name, const void* instance) {
        char id[32];
        std::snprintf(id, sizeof id, "%lx", static_cast<unsigned long>(reinterpret_cast<uintptr_t>(instance) & 0xfffffful));
        name_ = name;
        id_ = id;
        path_ = std::string("/tmp/perf-") + name + "-" + id + ".txt";
    }

    void write(const CpuMeter& m) {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - last_ < 1000.0) return;
        last_ = now;
        if (std::FILE* f = std::fopen("/tmp/ssp-perf", "r")) std::fclose(f);
        else return;
        const auto& st = frameStats();
        char line[384];
        std::snprintf(line, sizeof line, "%s %s %.1f audio %llu %llu peak %.4f ui %u %u %u %llu %llu %llu %llu %llu %llu %llu\n",
                      name_.c_str(), id_.c_str(), now, (unsigned long long)m.busyNanos(), (unsigned long long)m.audioNanos(),
                      double(m.peak()), unsigned(st.totalFrames.load()), unsigned(st.totalPainted.load()),
                      unsigned(st.totalGL.load()), (unsigned long long)st.paintUs.load(), (unsigned long long)st.copyUs.load(),
                      (unsigned long long)st.overlayUs.load(), (unsigned long long)st.glUs.load(),
                      (unsigned long long)st.patchInUs.load(), (unsigned long long)st.patchDrawUs.load(),
                      (unsigned long long)st.patchOutUs.load());
        const std::string tmp = path_ + ".part";  // whole lines only: a reader never sees half of one
        if (std::FILE* f = std::fopen(tmp.c_str(), "w")) {
            std::fputs(line, f);
            std::fclose(f);
            std::rename(tmp.c_str(), path_.c_str());
        }
    }

private:
    std::string name_, id_, path_;
    double last_ = -1e9;
};

}  // namespace sspkit
