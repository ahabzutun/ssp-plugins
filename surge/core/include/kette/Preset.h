// Plain-text preset format, shared by the desktop renderer and the SSP plugin's saved state.
// Not real-time safe (uses std::string); call it off the audio thread.
//
//   # comment
//   seed 1234          master seed
//   lock 4             0 = off, else 1, 2, 4, 8 bars
//   density 1.0        0..2
//   chaos 0.2          0..1
//   seeds 1 x.......x.......   box number (1-8), 16 steps, x = seed hit
//   wire 1 2 80 2 100  from, to, probability %, delay steps (0-16), velocity %
// Optional (left out when at their defaults):
//   bpm 170            internal tempo the pattern asks for
//   swing 0.1          0..0.5 of a step on every second 16th
//   damage 0.3         0..1, saturation then bit-crush
//   flood 12           most pulses in flight (0 = no limit)
//   restart rnd 1      when the chain dies: off / n steps / rnd (1, 2, 3 or 5), then the box to light
//   pauses 0.5         how often the beat falls away
//   pause-gap 8        least steps between pauses
//   pause-max 8        longest pause, steps
//   pause-mix 1 1 .6 .4 .3 .3   weights: cut hold throw stop rush half
//   return 0.6 1 3     chance of a hard hit when the beat comes back, and the boxes that hit
//   reverb 0.6 0.7     internal reverb: size, level
//   box 3 mode pick start beats roll 0.2 flam tune -2 decay 0.6 level 0.8 send 0.3
#pragma once

#include <string>

#include "kette/Engine.h"

namespace kette {

struct PresetError {
    int line = 0;  // 0 = no error
    std::string message;
};

// Parses text into graph + globals. Unknown keys are errors; missing keys keep defaults.
PresetError parsePreset(const std::string& text, Graph& graph, Globals& globals);

std::string writePreset(const Graph& graph, const Globals& globals);

}  // namespace kette
