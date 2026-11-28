#include "trip/PackMaker.h"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>

namespace trip {

bool makeDirs(const std::string& path) {
    std::string at;
    for (size_t i = 0; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            if (!at.empty() && mkdir(at.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
        if (i < path.size()) at += path[i];
    }
    return true;
}

MakeResult makePack(const std::string& dir, const std::vector<std::string>& recordings, const MakeOptions& options,
                    std::atomic<float>* progress, std::atomic<bool>* cancel) {
    MakeResult r;
    if (recordings.empty()) {
        r.error = "no recordings";
        return r;
    }
    if (!makeDirs(dir + "/loops")) {
        r.error = "cannot create " + dir + "/loops";
        return r;
    }
    Pack pack;
    pack.seed = options.seed;
    for (int s = 0; s < kSlots; ++s) pack.slots[size_t(s)].angle = defaultAngle(s);

    const size_t n = std::min(recordings.size(), size_t(kSlots));
    for (size_t k = 0; k < n; ++k) {
        if (cancel && cancel->load()) {
            r.slotLines[k] = "cancelled";
            break;
        }
        if (progress) progress->store(float(k) / float(n));
        const std::string& file = recordings[k];
        const size_t slash = file.find_last_of('/');
        const std::string name = slash == std::string::npos ? file : file.substr(slash + 1);
        std::string error;
        Audio src, loop;
        // enough for the longest loop, its crossfade tail and the search, if a cap is set
        double read = options.maxReadSec;
        if (options.loop.maxSec > 0.0) {
            const double need = options.loop.maxSec + options.loop.xfadeSec + 1.0;
            read = read > 0.0 ? std::min(read, need) : need;
        }
        if (!loadWavFile(file, src, error, 0.0, read)) {
            r.slotLines[k] = name + ": " + error;
            continue;
        }
        LoopReport rep;
        if (!buildLoop(std::move(src), options.loop, loop, rep, error)) {
            r.slotLines[k] = name + ": " + error;
            continue;
        }
        char loopName[32];
        std::snprintf(loopName, sizeof loopName, "loops/%02d.wav", int(k + 1));
        if (!writeWav16(dir + "/" + loopName, loop, error)) {
            r.error = error;
            return r;
        }
        PackSlot& slot = pack.slots[k];
        slot.loop = loopName;
        slot.source = file;
        slot.length = options.loop.maxSec;
        slot.xfade = double(rep.xfade) / kRate;
        r.reports[k] = rep;
        char line[160];
        std::snprintf(line, sizeof line, "%s: %.1f min, seam %+.1f dB%s", name.c_str(), double(rep.length) / kRate / 60.0,
                      double(rep.levelDiffDb), std::fabs(rep.levelDiffDb) > 3.0f ? " (uneven: may be heard)" : "");
        r.slotLines[k] = line;
        ++r.loops;
    }
    if (progress) progress->store(1.0f);
    if (r.loops == 0) {
        r.error = "no loop could be built";
        return r;
    }
    std::string error;
    if (!writePack(dir, pack, error)) {
        r.error = error;
        return r;
    }
    r.ok = true;
    return r;
}

}  // namespace trip
