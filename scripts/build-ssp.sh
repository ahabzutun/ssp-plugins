#!/bin/bash
# Cross-compile the Schwarm SSP plugin. Output: build-ssp/schwarm.so
set -e
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:$PATH"
if [ ! -f build-ssp/build.ninja ]; then
    cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/xcSSP-appleclang.cmake" "$@"
fi
cmake --build build-ssp
SO=$(find build-ssp -path "*armv7l-linux/schwarm.so" | head -1)
cp "$SO" build-ssp/schwarm.so
echo "built build-ssp/schwarm.so ($(du -h build-ssp/schwarm.so | cut -f1))"
