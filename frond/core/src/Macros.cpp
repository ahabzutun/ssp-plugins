#include "frond/Macros.h"

#include <algorithm>
#include <cmath>

namespace frond {

const char* themeName(Theme t) {
    static const char* names[THEME_COUNT] = { "custom", "four", "two-step", "broken", "half time", "sparse", "clusters" };
    return t >= 0 && t < THEME_COUNT ? names[t] : "?";
}

namespace {

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// below 0.5 toward calm, above toward wild, at 0.5 the value itself
float bend(float v, float m, float calm, float wild) {
    if (m < 0.5f) return v + (calm - v) * (0.5f - m) * 2.0f;
    return v + (wild - v) * (m - 0.5f) * 2.0f;
}
// the same in octaves, for times and rates (both ends > 0)
float bendLog(float v, float m, float calm, float wild) {
    return std::exp2(bend(std::log2(std::max(v, 1e-4f)), m, std::log2(calm), std::log2(wild)));
}
int bendInt(int v, float m, int calm, int wild) { return int(std::lround(bend(float(v), m, float(calm), float(wild)))); }

void theme(Settings& s, Theme t) {
    if (t == THEME_CUSTOM) return;
    s.form = t == THEME_CLUSTERS ? FORM_CLUSTERS : FORM_GRID;
    if (t == THEME_CLUSTERS) return;
    auto set = [](Drum& d, int hits, int rotate, float chance, bool anchor) {
        d.hits = hits;
        d.rotate = rotate;
        d.chance = chance;
        d.anchor = anchor;
        d.length = 16;
    };
    switch (t) {
        case THEME_FOUR: set(s.kick, 4, 0, 0.9f, true), set(s.snare, 2, 4, 0.9f, true); break;
        case THEME_TWO_STEP: set(s.kick, 3, 0, 0.85f, true), set(s.snare, 2, 4, 0.9f, true); break;
        case THEME_BROKEN: set(s.kick, 5, 2, 0.75f, false), set(s.snare, 3, 3, 0.75f, false); break;
        case THEME_HALF_TIME: set(s.kick, 2, 0, 0.85f, true), set(s.snare, 1, 8, 0.95f, false); break;
        case THEME_SPARSE: set(s.kick, 2, 0, 0.55f, true), set(s.snare, 1, 12, 0.55f, false); break;
        default: break;
    }
}

}  // namespace

void applyMacros(Settings& s, const Macros& in) {
    Macros m = in;
    for (float* f : { &m.density, &m.wander, &m.sway, &m.bloom, &m.contagion, &m.mutation, &m.rust, &m.weather, &m.room,
                      &m.dynamics })
        *f = clamp01(*f);
    theme(s, m.theme);

    // GROUND
    for (Drum* d : { &s.kick, &s.snare }) d->chance = clamp01(bend(d->chance, m.density, 0.15f, 1.0f));
    s.density = clamp01(bend(s.density, m.density, 0.0f, 1.0f));
    s.clusterRate = std::clamp(bendLog(s.clusterRate, m.density, 2.0f, 24.0f), 1.0f, 32.0f);
    s.growth = std::clamp(bend(s.growth, m.wander, 0.0f, 8.0f), 0.0f, 8.0f);
    s.gravity = clamp01(bend(s.gravity, m.wander, 1.0f, 0.0f));
    s.offGrid = clamp01(bend(s.offGrid, m.wander, 0.0f, 1.0f));
    s.baseSwing = std::clamp(bend(s.baseSwing, m.sway, 0.0f, 0.35f), 0.0f, 0.6f);
    for (Drum* d : { &s.kick, &s.snare }) d->driftMs = std::clamp(bend(d->driftMs, m.sway, 0.0f, 18.0f), 0.0f, 30.0f);
    s.swing = std::clamp(bend(s.swing, m.sway, 0.0f, 0.5f), 0.0f, 0.75f);
    s.levelDragMs = std::clamp(bend(s.levelDragMs, m.sway, 0.0f, 5.0f), -10.0f, 10.0f);
    s.jitterMs = std::clamp(bend(s.jitterMs, m.sway, 0.0f, 10.0f), 0.0f, 20.0f);

    // CANOPY
    s.branch = clamp01(bend(s.branch, m.bloom, 0.15f, 1.0f));
    s.depth = std::clamp(bendInt(s.depth, m.bloom, 1, 6), 1, kMaxDepth);
    s.span = std::clamp(bendLog(s.span, m.bloom, 1.0f, 16.0f), 0.5f, 32.0f);
    s.cascade = clamp01(bend(s.cascade, m.contagion, 0.0f, 1.0f));
    s.energy = clamp01(bend(s.energy, m.contagion, 0.0f, 1.0f));
    s.refill = clamp01(bend(s.refill, m.contagion, 0.0f, 0.9f));
    s.generations = std::clamp(bendInt(s.generations, m.contagion, 1, 4), 1, 4);
    s.mutation = clamp01(bend(s.mutation, m.mutation, 0.0f, 1.0f));
    s.pitchSpread = std::clamp(bend(s.pitchSpread, m.mutation, 0.0f, 12.0f), 0.0f, 24.0f);
    s.ratio = std::clamp(bend(s.ratio, m.mutation, 0.0f, 7.0f), 0.0f, 12.0f);
    for (float* f : { &s.crush, &s.decimate, &s.drive, &s.filter }) *f = clamp01(bend(*f, m.rust, 0.0f, 1.0f));
    for (float* f : { &s.crushChance, &s.decimateChance, &s.driveChance, &s.filterChance })
        *f = clamp01(bend(*f, m.rust, 0.0f, 0.8f));
    s.throwChance = clamp01(bend(s.throwChance, m.rust, 0.0f, 0.5f));

    // WEATHER
    s.evolve = clamp01(bend(s.evolve, m.weather, 0.0f, 1.0f));
    s.driftRate = std::clamp(bendLog(s.driftRate, m.weather, 0.25f, 3.0f), 0.25f, 4.0f);
    s.arc = clamp01(bend(s.arc, m.weather, 0.0f, 1.0f));
    s.spread = clamp01(bend(s.spread, m.room, 0.0f, 1.0f));
    s.distance = std::clamp(bend(s.distance, m.room, 0.0f, 1.0f), -1.0f, 1.0f);
    s.rotateBars = std::clamp(int(std::lround(bendLog(float(s.rotateBars), m.room, 16.0f, 1.0f))), 1, 16);
    s.rotateHz = std::clamp(bend(s.rotateHz, m.room, 0.0f, 1.0f), 0.0f, 2.0f);

    // KIT: every hit alike .. very dynamic
    s.accent = clamp01(bend(s.accent, m.dynamics, 0.0f, 1.0f));
    s.ghosts = clamp01(bend(s.ghosts, m.dynamics, 0.0f, 0.6f));
    s.contour = clamp01(bend(s.contour, m.dynamics, 0.0f, 1.0f));
    s.velTone = clamp01(bend(s.velTone, m.dynamics, 0.0f, 1.0f));
    for (Drum* d : { &s.kick, &s.snare }) d->velRange = clamp01(bend(d->velRange, m.dynamics, 0.0f, 0.5f));
}

}  // namespace frond
