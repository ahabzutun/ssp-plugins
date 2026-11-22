#!/bin/bash
# Build and run the engine tests natively; with a pack folder, also render 30 s of each mode.
#   scripts/test.sh [pack-folder]
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/schwarm-tests
if [ -n "$1" ]; then
    ./build-desktop/schwarm-render "$1" 30 build-desktop/auto.wav auto
    ./build-desktop/schwarm-render "$1" 30 build-desktop/touch.wav touch
    echo "renders: build-desktop/auto.wav, build-desktop/touch.wav"
fi
