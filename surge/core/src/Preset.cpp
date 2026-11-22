#include "kette/Preset.h"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace kette {

static bool boxIndex(int oneBased, int& out) {
    if (oneBased < 1 || oneBased > kBoxes) return false;
    out = oneBased - 1;
    return true;
}

static int lookup(const std::string& word, const char* (*name)(int), int count) {
    for (int i = 0; i < count; ++i)
        if (word == name(i)) return i;
    return -1;
}

static const char* modeName(int m) {
    return m == MODE_PICK ? "pick" : "split";
}

PresetError parsePreset(const std::string& text, Graph& graph, Globals& globals) {
    Graph g;
    Globals gl;
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;

    auto fail = [&](const std::string& msg) { return PresetError{ lineNo, msg }; };

    while (std::getline(in, line)) {
        ++lineNo;
        auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key)) continue;

        auto number = [&](float lo, float hi, float& out) {
            float v;
            if (!(ls >> v)) return false;
            out = std::clamp(v, lo, hi);
            return true;
        };
        auto integer = [&](int lo, int hi, int& out) {
            int v;
            if (!(ls >> v)) return false;
            out = std::clamp(v, lo, hi);
            return true;
        };

        if (key == "seed") {
            unsigned long v;
            if (!(ls >> v)) return fail("seed needs a number");
            gl.masterSeed = static_cast<uint32_t>(v);
        } else if (key == "lock") {
            int v;
            if (!(ls >> v) || !(v == 0 || v == 1 || v == 2 || v == 4 || v == 8)) return fail("lock must be 0, 1, 2, 4 or 8");
            gl.lockBars = v;
        } else if (key == "density") {
            if (!number(0.0f, 2.0f, gl.density)) return fail("density needs a number");
        } else if (key == "chaos") {
            if (!number(0.0f, 1.0f, gl.chaos)) return fail("chaos needs a number");
        } else if (key == "flood") {
            if (!integer(0, 64, gl.flood)) return fail("flood needs a number (0 = no limit)");
        } else if (key == "restart") {
            std::string v;
            if (!(ls >> v)) return fail("restart needs off, rnd or a number of steps");
            if (v == "off") gl.restart = 0;
            else if (v == "rnd") gl.restart = -1;
            else {
                try {
                    gl.restart = std::clamp(std::stoi(v), 0, 16);
                } catch (...) {
                    return fail("restart needs off, rnd or a number of steps");
                }
            }
            int b;
            if (ls >> b) {
                if (!boxIndex(b, gl.startBox)) return fail("restart box must be 1-8");
            }
        } else if (key == "pauses") {
            if (!number(0.0f, 1.0f, gl.pauses)) return fail("pauses needs a number 0-1");
        } else if (key == "pause-gap") {
            if (!integer(1, 64, gl.pauseGap)) return fail("pause-gap needs a number of steps");
        } else if (key == "pause-max") {
            if (!integer(1, 16, gl.pauseMax)) return fail("pause-max needs a number of steps");
        } else if (key == "pause-mix") {
            for (auto& w : gl.pauseMix)
                if (!number(0.0f, 1.0f, w)) return fail("pause-mix needs 6 weights: cut hold throw stop rush half");
        } else if (key == "return") {
            if (!number(0.0f, 1.0f, gl.returnChance)) return fail("return needs a chance 0-1, then boxes");
            int b, idx;
            uint8_t mask = 0;
            while (ls >> b) {
                if (!boxIndex(b, idx)) return fail("return boxes must be 1-8");
                mask |= uint8_t(1u << idx);
            }
            if (mask) gl.returnBoxes = mask;
        } else if (key == "swing") {
            if (!number(0.0f, 0.5f, gl.swing)) return fail("swing needs a number 0-0.5");
        } else if (key == "damage") {
            if (!number(0.0f, 1.0f, gl.damage)) return fail("damage needs a number 0-1");
        } else if (key == "reverb") {
            if (!number(0.0f, 1.0f, gl.verbSize) || !number(0.0f, 1.0f, gl.verbLevel))
                return fail("reverb needs size and level, 0-1");
        } else if (key == "bpm") {
            if (!number(0.0f, 300.0f, gl.bpm)) return fail("bpm needs a number");
        } else if (key == "box") {
            int box, b;
            if (!(ls >> box) || !boxIndex(box, b)) return fail("box needs a box 1-8");
            BoxSettings& s = gl.boxes[size_t(b)];
            std::string k;
            while (ls >> k) {
                std::string w;
                if (k == "mode") {
                    if (!(ls >> w) || (w != "split" && w != "pick")) return fail("mode is split or pick");
                    s.mode = w == "pick" ? MODE_PICK : MODE_SPLIT;
                } else if (k == "start") {
                    int v = (ls >> w) ? lookup(w, startName, START_COUNT) : -1;
                    if (v < 0) return fail("start is pattern, off, bar, half, beats, offbeats, thirds or 8ths");
                    s.start = uint8_t(v);
                } else if (k == "roll") {
                    int v = -1;
                    if (!number(0.0f, 1.0f, s.rollChance) || !(ls >> w) || (v = lookup(w, rollName, ROLL_COUNT)) <= 0)
                        return fail("roll needs a chance and a kind (roll flam burst accel rit stutter triplet)");
                    s.rollType = uint8_t(v);
                } else if (k == "tune") {
                    if (!number(-24.0f, 24.0f, s.tune)) return fail("tune needs semitones");
                } else if (k == "decay") {
                    if (!number(0.05f, 1.0f, s.decay)) return fail("decay needs a number 0.05-1");
                } else if (k == "level") {
                    if (!number(0.0f, 1.0f, s.level)) return fail("level needs a number 0-1");
                } else if (k == "send") {
                    if (!number(0.0f, 1.0f, s.send)) return fail("send needs a number 0-1");
                } else {
                    return fail("unknown box setting '" + k + "'");
                }
            }
        } else if (key == "seeds") {
            int box, b;
            std::string pattern;
            if (!(ls >> box >> pattern) || !boxIndex(box, b)) return fail("seeds needs a box 1-8 and a pattern");
            if (pattern.size() != kSteps) return fail("seed pattern must have 16 steps");
            uint16_t bits = 0;
            for (int s = 0; s < kSteps; ++s) {
                if (pattern[s] == 'x' || pattern[s] == 'X') bits |= (1u << s);
                else if (pattern[s] != '.' && pattern[s] != '-') return fail("seed pattern uses x and . only");
            }
            g.seeds[b] = bits;
        } else if (key == "wire") {
            int from, to, a, b, delay;
            float prob, vel;
            if (!(ls >> from >> to >> prob >> delay >> vel) || !boxIndex(from, a) || !boxIndex(to, b))
                return fail("wire needs: from to prob% delay vel%");
            Wire& w = g.wires[a][b];
            w.on = true;
            w.prob = std::clamp(prob / 100.0f, 0.0f, 1.0f);
            w.delay = std::clamp(delay, 0, kMaxDelay);
            w.velocity = std::clamp(vel / 100.0f, 0.25f, 1.0f);
        } else {
            return fail("unknown key '" + key + "'");
        }
    }
    graph = g;
    globals = gl;
    return {};
}

std::string writePreset(const Graph& graph, const Globals& globals) {
    const Globals d;  // defaults: only what differs is written for the newer settings
    std::ostringstream out;
    out << "seed " << globals.masterSeed << "\n";
    out << "lock " << globals.lockBars << "\n";
    out << "density " << globals.density << "\n";
    out << "chaos " << globals.chaos << "\n";
    if (globals.bpm > 0.0f) out << "bpm " << globals.bpm << "\n";
    if (globals.swing != d.swing) out << "swing " << globals.swing << "\n";
    if (globals.damage != d.damage) out << "damage " << globals.damage << "\n";
    if (globals.verbSize != d.verbSize || globals.verbLevel != d.verbLevel)
        out << "reverb " << globals.verbSize << " " << globals.verbLevel << "\n";
    if (globals.flood != d.flood) out << "flood " << globals.flood << "\n";
    if (globals.restart != d.restart || globals.startBox != d.startBox) {
        out << "restart ";
        if (globals.restart < 0) out << "rnd";
        else if (globals.restart == 0) out << "off";
        else out << globals.restart;
        out << " " << globals.startBox + 1 << "\n";
    }
    if (globals.pauses != d.pauses) out << "pauses " << globals.pauses << "\n";
    if (globals.pauseGap != d.pauseGap) out << "pause-gap " << globals.pauseGap << "\n";
    if (globals.pauseMax != d.pauseMax) out << "pause-max " << globals.pauseMax << "\n";
    if (globals.pauseMix != d.pauseMix) {
        out << "pause-mix";
        for (float w : globals.pauseMix) out << " " << w;
        out << "\n";
    }
    if (globals.returnChance != d.returnChance || globals.returnBoxes != d.returnBoxes) {
        out << "return " << globals.returnChance;
        for (int b = 0; b < kBoxes; ++b)
            if (globals.returnBoxes & (1u << b)) out << " " << b + 1;
        out << "\n";
    }
    const BoxSettings db;
    for (int b = 0; b < kBoxes; ++b) {
        const BoxSettings& s = globals.boxes[size_t(b)];
        std::ostringstream o;
        if (s.mode != db.mode) o << " mode " << modeName(s.mode);
        if (s.start != db.start) o << " start " << startName(s.start);
        if (s.rollChance != db.rollChance) o << " roll " << s.rollChance << " " << rollName(s.rollType);
        if (s.tune != db.tune) o << " tune " << s.tune;
        if (s.decay != db.decay) o << " decay " << s.decay;
        if (s.level != db.level) o << " level " << s.level;
        if (s.send != db.send) o << " send " << s.send;
        if (!o.str().empty()) out << "box " << b + 1 << o.str() << "\n";
    }
    for (int b = 0; b < kBoxes; ++b) {
        if (!graph.seeds[b]) continue;
        out << "seeds " << (b + 1) << " ";
        for (int s = 0; s < kSteps; ++s) out << ((graph.seeds[b] & (1u << s)) ? 'x' : '.');
        out << "\n";
    }
    for (int a = 0; a < kBoxes; ++a)
        for (int b = 0; b < kBoxes; ++b) {
            const Wire& w = graph.wires[a][b];
            if (!w.on) continue;
            out << "wire " << (a + 1) << " " << (b + 1) << " " << w.prob * 100.0f << " " << w.delay << " "
                << w.velocity * 100.0f << "\n";
        }
    return out.str();
}

}  // namespace kette
