// Packs: a folder on the card with the built loops and a text file describing the 16 slots.
//
//   /media/BOOT/trip/packs/<name>/
//     pack.trip      text, one line per slot (see writePack)
//     loops/01.wav   built loops, 48 kHz 16-bit, mono or stereo
//
// pack.trip:
//   trip-pack 1
//   seed 7
//   slot 1 loop="loops/01.wav" source="/media/BOOT/samples/rain.wav" start=0 length=0 xfade=4 gain=0 angle=-63.4 distance=0.3
//   ...                            (start / length / xfade in seconds, gain in dB, angle in degrees)
// Slots that are not listed are empty. source/start/length/xfade say how the loop was built, so
// it can be rebuilt with other settings; playing needs only loop, gain, angle and distance.
//
// File I/O: worker thread / desktop only.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "trip/Dsp.h"
#include "trip/Stream.h"

namespace trip {

struct PackSlot {
    std::string loop;      // relative to the pack folder; empty = empty slot
    std::string source;    // the recording it was built from
    double start = 0.0, length = 0.0, xfade = 4.0;
    float gainDb = 0.0f;
    float angle = 0.0f, distance = 0.3f;
    bool empty() const { return loop.empty(); }
};

struct Pack {
    std::string name;  // folder name
    uint32_t seed = 1;
    std::array<PackSlot, kSlots> slots;
};

// Default room position of a grid cell: the grid laid out around the listener, row 1 in front,
// row 4 behind, column 1 left, column 4 right. Only a starting point; each slot can be moved.
float defaultAngle(int slot);

bool readPack(const std::string& dir, Pack& pack, std::string& error);
bool writePack(const std::string& dir, const Pack& pack, std::string& error);

// Opens one slot's loop for streaming (worker): starts at startFrame, prefilled, settings applied.
std::unique_ptr<SlotStream> openSlot(const std::string& dir, const PackSlot& slot, int64_t startFrame,
                                     std::string& error);

}  // namespace trip
