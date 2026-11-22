#!/bin/bash
# Cross-compile the Hypha SSP plugin. Output: build-ssp/hypha.so
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
if [ ! -f build-ssp/build.ninja ]; then
    cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/xcSSP-appleclang.cmake" "$@"
fi
cmake --build build-ssp
SO=$(find build-ssp -path "*armv7l-linux/hypha.so" | head -1)
cp "$SO" build-ssp/hypha.so
echo "built build-ssp/hypha.so ($(du -h build-ssp/hypha.so | cut -f1))"
