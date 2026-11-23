#!/bin/bash
# Build and run the engine tests natively, then render 10 s (quad) to build-desktop/render.wav.
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/spore-tests
./build-desktop/spore-render 10 build-desktop/render.wav harmonic field=1 speed=0.15
