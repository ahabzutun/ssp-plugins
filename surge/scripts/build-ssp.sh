#!/bin/bash
# Cross-compile the Surge SSP plugin. Output: build-ssp/surge.so
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
if [ ! -f build-ssp/build.ninja ]; then
    cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/xcSSP-appleclang.cmake" "$@"
fi
cmake --build build-ssp
SO=$(find build-ssp -path "*armv7l-linux/surge.so" | head -1)
cp "$SO" build-ssp/surge.so
echo "built build-ssp/surge.so ($(du -h build-ssp/surge.so | cut -f1))"
