#!/bin/bash
# Build and run the engine tests natively, then a short CPU bench (Mac numbers only).
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/veya-tests
./build-desktop/veya-bench 1
