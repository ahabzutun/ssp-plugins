// The GPU parts are not rendered by the screens harness: empty stand-ins for FrondGL / CloudGL.
#if SCREENS_MOD_frond
#include "FrondGL.h"
void GLGeometry::put(std::vector<float>&, float, float, juce::Colour, float) {}
void GLGeometry::line(float, float, float, float, juce::Colour, float) {}
void GLGeometry::rect(float, float, float, float, juce::Colour, float) {}
void GLGeometry::disc(float, float, float, juce::Colour, float) {}
void GLGeometry::ring(float, float, float, juce::Colour, float) {}
void GLGeometry::frame(float, float, float, float, juce::Colour, float) {}
FrondGL::~FrondGL() {}
bool FrondGL::init() { return false; }
void FrondGL::draw(const GLGeometry&, int, int, const int[4], int, int) {}
#endif
#if SCREENS_MOD_hypha
#include "CloudGL.h"
CloudGL::~CloudGL() {}
bool CloudGL::init() { return false; }
void CloudGL::draw(const schwarm::CloudGeometry&, float, float, int, int, const int[4], int, int) {}
#endif
