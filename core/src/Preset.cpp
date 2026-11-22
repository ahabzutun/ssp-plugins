#include "kette/Preset.h"

#include <algorithm>
#include <sstream>

namespace kette {

static bool boxIndex(int oneBased, int& out) {
    if (oneBased < 1 || oneBased > kBoxes) return false;
    out = oneBased - 1;
    return true;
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

        if (key == "seed") {
            unsigned long v;
            if (!(ls >> v)) return fail("seed needs a number");
            gl.masterSeed = static_cast<uint32_t>(v);
        } else if (key == "lock") {
            int v;
            if (!(ls >> v) || !(v == 0 || v == 1 || v == 2 || v == 4 || v == 8)) return fail("lock must be 0, 1, 2, 4 or 8");
            gl.lockBars = v;
        } else if (key == "density") {
            float v;
            if (!(ls >> v)) return fail("density needs a number");
            gl.density = std::clamp(v, 0.0f, 2.0f);
        } else if (key == "chaos") {
            float v;
            if (!(ls >> v)) return fail("chaos needs a number");
            gl.chaos = std::clamp(v, 0.0f, 1.0f);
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
    std::ostringstream out;
    out << "seed " << globals.masterSeed << "\n";
    out << "lock " << globals.lockBars << "\n";
    out << "density " << globals.density << "\n";
    out << "chaos " << globals.chaos << "\n";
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
