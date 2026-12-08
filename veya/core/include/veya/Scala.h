// Scala tuning files (https://www.huygens-fokker.org/scala/scl_format.html).
//
// .scl: lines starting with '!' are comments. The first other line is a description, the next the
// number of pitches, then one pitch per line: with a '.' it is cents ("386.31"), otherwise a ratio
// ("5/4") or a whole number ("2" = 2/1). Anything after the number on a line is ignored. The last
// pitch is the period (usually 2/1); 1/1 is implied as degree 0. Pitches need not be sorted or
// inside the period: Veya folds them into one period and sorts them.
//
// .kbm (optional, same name next to the .scl): a keyboard mapping. Veya uses two things from it:
// the reference note and frequency, which fix where the scale sits (instead of the Root knob), and
// the mapping, whose unused degrees ('x') are left out of the tuning.
#pragma once

#include <string>

#include "veya/Tuning.h"

namespace veya {

struct ScalaFile {
    Tuning tuning;          // degrees and period; rootHz left at the Tuning default
    std::string description;
    int pitches = 0;        // as the file says (the period counts)
};

// false and a reason in error when the text is not a usable .scl
bool parseScl(const std::string& text, ScalaFile& out, std::string& error);

struct Kbm {
    int size = 0;            // map size (0 = every degree in turn)
    int first = 0, last = 127;
    int middle = 60;         // the key degree 0 is mapped to
    int reference = 69;      // the key whose frequency is given
    float referenceHz = 440.0f;
    int octaveDegree = 0;    // the degree that counts as the period of the mapping (0 = the scale's)
    int map[128] = {};       // degree per map position, -1 = unused ('x')
};

bool parseKbm(const std::string& text, Kbm& out, std::string& error);

// The tuning with the mapping applied: rootHz from the reference note, degrees the mapping leaves out
// dropped (if that would leave none, all are kept).
Tuning applyKbm(const Tuning& t, const Kbm& k);

}  // namespace veya
