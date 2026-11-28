#!/bin/bash
# Build and run the engine tests natively, then render the built-in quad loop through Thrum
# (build-desktop/render.wav: 4 channels, FL FR RL RR).
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/thrum-tests
./build-desktop/thrum-render synth build-desktop/render.wav thr1=-24 ratio1=4 thr2=-30 ratio2=3 thr3=-30 ratio3=4 mk1=3
