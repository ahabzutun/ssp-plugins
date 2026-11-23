#!/bin/bash
# Build and run the engine tests natively, then render the presets to build-desktop/renders/.
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/frond-tests
mkdir -p build-desktop/renders
for p in default sparse dense rush drag grid leaves wide fast; do
    ./build-desktop/frond-render 16 "build-desktop/renders/$p.wav" "$p" 120 1
done
