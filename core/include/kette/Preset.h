// Plain-text preset format, shared by the desktop renderer and the SSP plugin's saved state.
// Not real-time safe (uses std::string); call it off the audio thread.
//
//   # comment
//   seed 1234          master seed
//   lock 4             0 = off, else 1, 2, 4, 8 bars
//   density 1.0        0..2
//   chaos 0.2          0..1
//   seeds 1 x.......x.......   box number (1-8), 16 steps, x = seed hit
//   wire 1 2 80 2 100  from, to, probability %, delay steps, velocity %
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
