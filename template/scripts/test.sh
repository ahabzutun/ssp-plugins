#!/bin/bash
# Build and run the engine tests natively, then render 8 s to build-desktop/render.wav.
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/tmpl-tests
./build-desktop/tmpl-render 8 build-desktop/render.wav 120 1 0.5
