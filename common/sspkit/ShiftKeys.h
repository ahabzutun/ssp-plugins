// The two shift buttons. Pressed together they open / close the host's system (MIDI learn) screen,
// so a module acts on a shift button only on a lone *release*: its press was seen here not long ago
// and the other shift button was not held at any point in between.
//
// A button counts as held only within kHoldS of its press: the SSP forgets button states when a
// plugin's screen is hidden, so a release can get lost and must not block forever.
//
//   void PluginEditor::onRightShiftButton(bool v) {
//       ssp::BaseEditor::onRightShiftButton(v);  // button highlight
//       if (!shift_.right(v)) return;           // act on a lone release
//       ...
//   }
//
// A module without a use for one of them still passes it on (shift_.right(v);) so the pair is tracked.
// Plain C++, no JUCE.
#pragma once

#include <chrono>

namespace sspkit {

class ShiftKeys {
public:
    static constexpr double kHoldS = 5.0;

    bool left(bool down) { return act(ls_, rs_, down, now()); }
    bool right(bool down) { return act(rs_, ls_, down, now()); }
    // with an explicit time in seconds (tests)
    bool left(bool down, double t) { return act(ls_, rs_, down, t); }
    bool right(bool down, double t) { return act(rs_, ls_, down, t); }

    static double now() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

private:
    bool act(double& mine, double other, bool v, double t) {
        const bool otherHeld = other > 0.0 && t - other < kHoldS;
        if (v) {
            combo_ = otherHeld;
            mine = t;
            return false;
        }
        const bool fire = mine > 0.0 && t - mine < kHoldS && !combo_ && !otherHeld;
        mine = 0.0;
        if (!otherHeld) combo_ = false;
        return fire;
    }

    double ls_ = 0.0, rs_ = 0.0;  // press time in seconds, 0 = up
    bool combo_ = false;          // both were down at some point since this press
};

}  // namespace sspkit
