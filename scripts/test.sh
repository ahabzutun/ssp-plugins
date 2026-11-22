#!/bin/bash
# Build and run the engine tests natively, then render the example preset.
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/surge-tests
./build-desktop/surge-render presets/example.kette 8 170 build-desktop/example.wav > build-desktop/example.txt
echo "hit log: build-desktop/example.txt, audio: build-desktop/example.wav"
