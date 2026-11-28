#include "trip/Pack.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace trip {

float defaultAngle(int slot) {
    const float u = (float(slot % 4) - 1.5f) / 1.5f;   // -1 left .. 1 right
    const float v = (float(slot / 4) - 1.5f) / 1.5f;   // -1 front .. 1 behind
    return std::atan2(u, -v) * 180.0f / kPi;
}

namespace {

// key=value pairs, values optionally in double quotes
bool parseFields(const std::string& rest, PackSlot& s) {
    size_t i = 0;
    while (i < rest.size()) {
        while (i < rest.size() && rest[i] == ' ') ++i;
        if (i >= rest.size()) break;
        const size_t eq = rest.find('=', i);
        if (eq == std::string::npos) return false;
        const std::string key = rest.substr(i, eq - i);
        std::string value;
        i = eq + 1;
        if (i < rest.size() && rest[i] == '"') {
            const size_t end = rest.find('"', i + 1);
            if (end == std::string::npos) return false;
            value = rest.substr(i + 1, end - i - 1);
            i = end + 1;
        } else {
            const size_t end = rest.find(' ', i);
            value = rest.substr(i, end == std::string::npos ? std::string::npos : end - i);
            i = end == std::string::npos ? rest.size() : end;
        }
        if (key == "loop") s.loop = value;
        else if (key == "source") s.source = value;
        else if (key == "start") s.start = std::atof(value.c_str());
        else if (key == "length") s.length = std::atof(value.c_str());
        else if (key == "xfade") s.xfade = std::atof(value.c_str());
        else if (key == "gain") s.gainDb = float(std::atof(value.c_str()));
        else if (key == "angle") s.angle = float(std::atof(value.c_str()));
        else if (key == "distance") s.distance = float(std::atof(value.c_str()));
        // unknown keys: ignored, so newer packs still load
    }
    return true;
}

}  // namespace

bool readPack(const std::string& dir, Pack& pack, std::string& error) {
    std::ifstream in(dir + "/pack.trip");
    if (!in) {
        error = "no pack.trip in " + dir;
        return false;
    }
    pack = Pack{};
    std::string clean = dir;
    while (clean.size() > 1 && clean.back() == '/') clean.pop_back();
    const size_t slash = clean.find_last_of('/');
    pack.name = slash == std::string::npos ? clean : clean.substr(slash + 1);
    for (int s = 0; s < kSlots; ++s) pack.slots[size_t(s)].angle = defaultAngle(s);

    std::string line;
    bool header = false;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("trip-pack", 0) == 0) {
            header = true;
        } else if (line.rfind("seed ", 0) == 0) {
            pack.seed = uint32_t(std::strtoul(line.c_str() + 5, nullptr, 10));
        } else if (line.rfind("slot ", 0) == 0) {
            char* end = nullptr;
            const long n = std::strtol(line.c_str() + 5, &end, 10);
            if (n < 1 || n > kSlots) {
                error = "pack.trip line " + std::to_string(lineNo) + ": slot number 1-16";
                return false;
            }
            PackSlot& s = pack.slots[size_t(n - 1)];
            if (!parseFields(std::string(end), s)) {
                error = "pack.trip line " + std::to_string(lineNo) + ": can't read it";
                return false;
            }
        }
    }
    if (!header) {
        error = "pack.trip has no trip-pack header";
        return false;
    }
    return true;
}

bool writePack(const std::string& dir, const Pack& pack, std::string& error) {
    std::ofstream out(dir + "/pack.trip");
    if (!out) {
        error = "cannot write " + dir + "/pack.trip";
        return false;
    }
    out << "trip-pack 1\nseed " << pack.seed << "\n";
    char num[64];
    for (int i = 0; i < kSlots; ++i) {
        const PackSlot& s = pack.slots[size_t(i)];
        if (s.empty()) continue;
        auto clean = [](std::string v) {  // a double quote would end the value early
            for (char& c : v)
                if (c == '"') c = '\'';
            return v;
        };
        out << "slot " << (i + 1) << " loop=\"" << clean(s.loop) << "\" source=\"" << clean(s.source) << "\"";
        std::snprintf(num, sizeof num, " start=%g length=%g xfade=%g", s.start, s.length, s.xfade);
        out << num;
        std::snprintf(num, sizeof num, " gain=%g angle=%.1f distance=%.2f", double(s.gainDb), double(s.angle),
                      double(s.distance));
        out << num << "\n";
    }
    if (!out) {
        error = "write failed: " + dir + "/pack.trip";
        return false;
    }
    return true;
}

std::unique_ptr<SlotStream> openSlot(const std::string& dir, const PackSlot& slot, int64_t startFrame,
                                     std::string& error) {
    if (slot.empty()) return nullptr;
    auto src = std::make_unique<FileLoopSource>();
    if (!src->open(dir + "/" + slot.loop, error)) return nullptr;
    auto s = std::make_unique<SlotStream>(std::move(src), startFrame);
    s->gain = std::pow(10.0f, slot.gainDb / 20.0f);
    s->angle = slot.angle;
    s->distance = slot.distance;
    return s;
}

}  // namespace trip
