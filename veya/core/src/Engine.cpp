#include "veya/Engine.h"

namespace veya {

void Engine::prepare(float sampleRate) {
    for (auto& l : lanes_) l.prepare(sampleRate, s_.speed);
    tuning_ = builtin(s_.scale, s_.root);
    warp_.prepare(sampleRate / float(kN), kBins);
    warp_.build(s_.warp);
    warpBuilt_ = true;
    spread();
}

// lane l's frames come l quarter-hops early, so their FFTs fall in different host blocks
void Engine::spread() {
    for (int l = 0; l < kLanes; ++l) {
        lanes_[l].setGridOffset(l * lanes_[l].hop() / kLanes);
        lanes_[l].reset();
    }
}

void Engine::set(const Settings& s) {
    if (s.tuning) {
        if (!custom_ || s.tuningId != customId_) {
            tuning_ = *s.tuning;
            custom_ = true;
            customId_ = s.tuningId;
            ++tuningGen_;
        }
    } else if (custom_ || s.scale != s_.scale || s.root != s_.root) {
        tuning_ = builtin(s.scale, s.root);
        custom_ = false;
        ++tuningGen_;
    }
    if (!warpBuilt_ || s.warp != s_.warp) {
        warp_.build(s.warp);
        warpBuilt_ = true;
    }
    const bool speedChanged = s.speed != s_.speed;
    const bool economyChanged = s.overlap != s_.overlap || s.peakFloorDb != s_.peakFloorDb;
    s_ = s;
    if (speedChanged || economyChanged) {
        for (int l = 0; l < kLanes; ++l) {
            if (economyChanged) lanes_[l].setEconomy(s.overlap, s.peakFloorDb);
            lanes_[l].setSpeed(s.speed);  // resets the lane
            lanes_[l].setGridOffset(l * lanes_[l].hop() / kLanes);
        }
    }
    ls_.attraction = s.attraction;
    ls_.mix = s.mix;
    ls_.focus = s.focus;
    ls_.ring = s.ring;
    ls_.tuningGen = tuningGen_;
    ls_.tuning = &tuning_;
    ls_.edge = s.edge;
    ls_.sensitivity = s.sensitivity;
    ls_.hold = s.hold;
    ls_.fade = s.fade;
    ls_.glide = s.glide;
    ls_.purity = s.purity;
    ls_.time = s.time;
    ls_.energy = s.energy;
    ls_.warp = (warp_.moves || warp_.gains) ? &warp_ : nullptr;
}

void Engine::reset() {
    spread();
}

void Engine::process(float* const* io, const bool* active, int n) {
    for (int l = 0; l < kLanes; ++l) {
        if (!active[l]) {
            wasActive_[l] = false;
            continue;
        }
        if (!wasActive_[l]) {  // newly patched: start clean (keeps its place in the spread)
            lanes_[l].reset();
            wasActive_[l] = true;
        }
        lanes_[l].setViewing(l == s_.viewLane);
        lanes_[l].process(io[l], io[l], n, ls_);
    }
}

}  // namespace veya
