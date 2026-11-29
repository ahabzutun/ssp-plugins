#!/bin/bash
# Cross-compile a module's SSP plugin. Run from the module's folder (its scripts/build-ssp.sh does):
#   common/scripts/build-ssp.sh <name> [cmake options for the first configure]
# Output: build-ssp/<name>.so - the file deploy.sh, SSP Manager's staging link and
# /tmp/ssp-deploy.sh copy. (A bare `cmake --build build-ssp` leaves it stale.)
# The first build compiles JUCE and takes a few minutes.
set -e
NAME="$1"
[ -n "$NAME" ] || { echo "usage: $0 <name> [cmake options]"; exit 1; }
shift
[ -f ssp/CMakeLists.txt ] || { echo "run from a module folder (no ssp/CMakeLists.txt in $PWD)"; exit 1; }
export PATH="/opt/homebrew/bin:$PATH"
if [ ! -f build-ssp/build.ninja ]; then
    cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/xcSSP-appleclang.cmake" "$@"
fi
cmake --build build-ssp
SO=$(find build-ssp -path "*armv7l-linux/$NAME.so" | head -1)
[ -n "$SO" ] || { echo "no $NAME.so in build-ssp"; exit 1; }
cp "$SO" "build-ssp/$NAME.so"
echo "built build-ssp/$NAME.so ($(du -h "build-ssp/$NAME.so" | cut -f1))"
