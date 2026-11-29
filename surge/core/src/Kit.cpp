#include "kette/Kit.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

#include "ahz/Wav.h"

namespace kette {

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isWavName(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;  // hidden files, macOS "._" resource forks
    const std::string l = lower(name);
    return l.size() > 4 && (l.compare(l.size() - 4, 4, ".wav") == 0);
}

// "3-snare.wav" -> 2 (box index), anything else -> -1
int boxPrefix(const std::string& name) {
    if (name.size() < 2) return -1;
    if (name[0] < '1' || name[0] > '8') return -1;
    const char sep = name[1];
    if (sep != '-' && sep != '_' && sep != ' ' && sep != '.') return -1;
    return name[0] - '1';
}

}  // namespace

bool decodeWav(const uint8_t* bytes, size_t size, Sample& out, std::string& error, float maxSeconds) {
    return ahz::decodeWavMono(bytes, size, out.data, out.sampleRate, error, maxSeconds);
}

bool loadWav(const std::string& path, Sample& out, std::string& error, float maxSeconds) {
    if (ahz::loadWavMono(path, out.data, out.sampleRate, error, maxSeconds)) return true;
    if (error.rfind("cannot open", 0) == 0) error = "cannot open";  // the kit log names the file already
    return false;
}

std::array<std::string, kBoxes> assignKitFiles(std::vector<std::string> fileNames) {
    std::array<std::string, kBoxes> boxes{};
    fileNames.erase(std::remove_if(fileNames.begin(), fileNames.end(), [](const std::string& n) { return !isWavName(n); }),
                    fileNames.end());
    std::sort(fileNames.begin(), fileNames.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });

    std::vector<std::string> rest;
    for (const auto& n : fileNames) {
        const int b = boxPrefix(n);
        if (b >= 0 && boxes[b].empty())
            boxes[b] = n;
        else
            rest.push_back(n);
    }
    size_t next = 0;
    for (auto& slot : boxes)
        if (slot.empty() && next < rest.size()) slot = rest[next++];
    return boxes;
}

std::unique_ptr<Kit> loadKit(const std::string& dir, const std::vector<std::string>& fileNames, std::string& log) {
    auto kit = std::make_unique<Kit>();
    std::string clean = dir;
    while (clean.size() > 1 && clean.back() == '/') clean.pop_back();
    kit->path = clean;
    const auto slash = clean.find_last_of('/');
    kit->name = slash == std::string::npos ? clean : clean.substr(slash + 1);

    const auto files = assignKitFiles(fileNames);
    for (int b = 0; b < kBoxes; ++b) {
        if (files[b].empty()) continue;
        std::string err;
        Sample& s = kit->samples[b];
        if (loadWav(kit->path + "/" + files[b], s, err)) {
            s.name = files[b];
        } else {
            s = Sample{};
            log += files[b] + ": " + err + "\n";
        }
    }
    return kit;
}

int gesture(int roll, GestureHit* out) {
    int n = 0;
    auto add = [&](float off, float vel, float gate = 0.0f) { out[n++] = GestureHit{ off, vel, gate }; };
    switch (roll) {
        case ROLL_ROLL:  // four even hits in the step, swelling
            add(0.0f, 0.8f); add(0.25f, 0.6f); add(0.5f, 0.75f); add(0.75f, 0.9f);
            break;
        case ROLL_FLAM:  // a soft grace note, then the hit
            add(0.0f, 0.45f); add(0.12f, 1.0f);
            break;
        case ROLL_BURST:  // a fast spray that dies away
            for (int i = 0; i < 6; ++i) add(0.09f * float(i), 1.0f - 0.13f * float(i));
            break;
        case ROLL_ACCEL: {  // gaps shrink over two steps
            const float at[] = { 0.0f, 0.6f, 1.05f, 1.4f, 1.65f, 1.85f };
            for (int i = 0; i < 6; ++i) add(at[i], 0.55f + 0.09f * float(i));
            break;
        }
        case ROLL_RIT: {  // gaps grow over two steps
            const float at[] = { 0.0f, 0.2f, 0.45f, 0.8f, 1.25f, 1.85f };
            for (int i = 0; i < 6; ++i) add(at[i], 1.0f - 0.09f * float(i));
            break;
        }
        case ROLL_STUT:  // the start of the sound, cut short, four times
            for (int i = 0; i < 4; ++i) add(0.33f * float(i), 1.0f, 0.2f);
            break;
        case ROLL_TRI:  // 8th-note triplets over two steps
            add(0.0f, 1.0f); add(2.0f / 3.0f, 0.8f); add(4.0f / 3.0f, 0.85f);
            break;
        default: add(0.0f, 1.0f);
    }
    return n;
}

}  // namespace kette
