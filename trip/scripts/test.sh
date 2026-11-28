#!/bin/bash
# Build the desktop tools and run the engine tests natively.
#   trip-pack <pack-dir> <recordings...>        build a pack (see desktop/pack.cpp)
#   trip-render <pack-dir> <seconds> <out.wav>  listen to it (see desktop/render.cpp)
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
cmake -S desktop -B build-desktop -G Ninja >/dev/null
cmake --build build-desktop
./build-desktop/trip-tests
