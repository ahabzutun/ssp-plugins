// The GPU parts are not rendered by the screens harness: empty stand-ins for FrondGL / CloudGL.
#if SCREENS_MOD_frond
#include "FrondGL.h"
// (the geometry itself, FrondGeometry.cpp, is real: the main view paints it in software here)
FrondGL::~FrondGL() {}
bool FrondGL::init() { return false; }
void FrondGL::draw(const GLGeometry&, int, int, const int[4], int, int, float, float, float) {}
bool FrondGL::capture(int, int, const std::string&) { return false; }
void FrondGL::writeLog(const std::string&, float) const {}
void FrondGL::reloadShaders() {}
#endif
#if SCREENS_MOD_hypha
#include "CloudGL.h"
CloudGL::~CloudGL() {}
bool CloudGL::init() { return false; }
void CloudGL::draw(const schwarm::CloudGeometry&, float, float, int, int, const int[4], int, int) {}
#endif
