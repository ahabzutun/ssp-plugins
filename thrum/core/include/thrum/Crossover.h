// Crossover building blocks: a trapezoidal state-variable filter (Andy Simper / Cytomic) on four
// lanes, and a Linkwitz-Riley 4th-order split made from two of them.
//
// Why an SVF instead of biquads: at 96 / 192 kHz a 40 Hz biquad in float32 has its poles almost on
// the unit circle (noisy, drifting); the SVF stays clean there, costs about the same, and its
// frequency can move without clicks.
//
// The split: LR4 low-pass = two Butterworth low-passes in series; LR4 low + high = a 2nd-order
// allpass at the same frequency, and the first SVF already gives that allpass (x - 2k*band).
// So high = allpass - low: one subtraction instead of two more filters, and low + high is an exact
// allpass by construction (flat magnitude whatever the gains of the other bands do).
#pragma once

#include "thrum/F4.h"

namespace thrum {

// Coefficients for one frequency, shared by every filter running at that frequency.
struct SvfCoefs {
    F4 a1, a2, g;   // splatted, so the per-sample code needs no lane broadcasts
    F4 twoK;        // 2k, for the allpass
    void set(float freq, float sampleRate);  // Butterworth (k = sqrt 2)
};

struct Svf {
    F4 ic1{}, ic2{};
    void reset() { ic1 = ic2 = splat(0.0f); }
    // one sample; returns low-pass, writes band-pass
    inline F4 tick(F4 x, const SvfCoefs& c, F4& bp) {
        const F4 v3 = x - ic2;
        const F4 v1 = mla(c.a1 * ic1, c.a2, v3);
        const F4 v2 = mla(ic2, c.g, v1);  // = ic2 + a2*ic1 + a3*v3, one multiply-add fewer
        ic1 = v1 + v1 - ic1;
        ic2 = v2 + v2 - ic2;
        bp = v1;
        return v2;
    }
    // one sample of the 2nd-order allpass at the coefficients' frequency
    inline F4 allpass(F4 x, const SvfCoefs& c) {
        F4 bp;
        tick(x, c, bp);
        return x - c.twoK * bp;
    }
};

// Linkwitz-Riley 4th-order split: two SVFs per sample.
struct Split {
    Svf a, b;
    void reset() {
        a.reset();
        b.reset();
    }
    inline void tick(F4 x, const SvfCoefs& c, F4& low, F4& high) {
        F4 bp, unused;
        const F4 lp1 = a.tick(x, c, bp);
        low = b.tick(lp1, c, unused);
        high = (x - c.twoK * bp) - low;  // allpass - low
    }
};

}  // namespace thrum
