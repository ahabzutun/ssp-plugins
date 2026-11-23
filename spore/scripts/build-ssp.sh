#!/bin/bash
# Cross-compile the Spore SSP plugin. Output: build-ssp/spore.so
# The first build compiles JUCE and takes a few minutes.
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
if [ ! -f build-ssp/build.ninja ]; then
    cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/xcSSP-appleclang.cmake" "$@"
fi
cmake --build build-ssp
SO=$(find build-ssp -path "*armv7l-linux/spore.so" | head -1)
cp "$SO" build-ssp/spore.so
echo "built build-ssp/spore.so ($(du -h build-ssp/spore.so | cut -f1))"
