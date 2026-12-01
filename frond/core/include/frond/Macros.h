// The main view's macros: one control moves several settings along one path, from calm to wild.
// At 0.5 (the default) a macro leaves the settings as they are, so the single settings in SETUP
// are the centre; turning down bends every setting it moves toward its calm end, turning up
// toward its wild end. Plain functions of the settings: the plugin applies them once per block.
#pragma once

#include "frond/Engine.h"

namespace frond {

// Theme: the groove the grown rhythm starts from. Custom = the kick and snare pages in SETUP.
enum Theme { THEME_CUSTOM, THEME_FOUR, THEME_TWO_STEP, THEME_BROKEN, THEME_HALF_TIME, THEME_SPARSE,
             THEME_CLUSTERS, THEME_COUNT };
const char* themeName(Theme t);

struct Macros {
    Theme theme = THEME_CUSTOM;
    float density = 0.5f;    // kick + snare chance, add against drop, cluster rate
    float wander = 0.5f;     // growth, gravity (down), off-grid
    float sway = 0.5f;       // base swing, drift, burst swing, level drag, jitter
    float bloom = 0.5f;      // branch, depth, span
    float contagion = 0.5f;  // cascade, energy, refill, generations
    float mutation = 0.5f;   // mutation, pitch spread, ratio
    float rust = 0.5f;       // every effect amount and chance, the throw
    float weather = 0.5f;    // evolve, drift rate, arc
    float room = 0.5f;       // spread, distance, rotation
    float dynamics = 0.5f;   // accents, ghosts, burst contours, vel tone, velocity range
};

// Bends s by the macros (each clamped to 0..1 first). All at 0.5 with THEME_CUSTOM: s unchanged.
void applyMacros(Settings& s, const Macros& m);

}  // namespace frond
