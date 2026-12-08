// Tunings: a set of degrees (cents above the root, within one period) repeated every period.
// Attraction pulls a frequency toward the nearest degree in any period.
//
// Milestone 1 has a small built-in list; milestone 4 reads Scala .scl / .kbm files from the card.
#pragma once

namespace veya {

constexpr int kMaxDegrees = 128;

struct Tuning {
    float degrees[kMaxDegrees] = {};  // cents, sorted, 0 <= c < period (degree 0 = the root)
    int count = 0;
    float period = 1200.0f;  // cents (1200 = an octave)
    float rootHz = 261.6256f;  // frequency of degree 0 in some period (C4 by default)

    // Cents above rootHz of the degree nearest to c (also cents above rootHz, any period).
    float nearest(float c) const;
};

// A chord as a tuning: its notes' pitch classes, repeating every octave, rooted at the first note.
// n = 0 gives an empty tuning (count 0: no attraction).
Tuning chordTuning(const float* hz, int n);
// A chord on a scale: for each chord note the scale degree nearest to it, repeating every period.
Tuning scaleAndChord(const Tuning& scale, const float* hz, int n);

// Built-in tunings (12-EDO scales and a few equal divisions). index 0 .. builtinCount() - 1.
int builtinCount();
const char* builtinName(int index);
// root: semitones above C (0 = C .. 11 = B), in 12-EDO from A4 = 440 Hz
Tuning builtin(int index, int root);

}  // namespace veya
