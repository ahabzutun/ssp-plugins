#!/bin/bash
# Cross-compile statetap.so for the SSP (Apple clang + homebrew arm-linux-gnueabihf binutils, like Surge).
set -e
cd "$(dirname "$0")"
BR=$HOME/SDKs/buildroot/arm-rockchip-linux-gnueabihf_sdk-buildroot
SYS=$BR/arm-rockchip-linux-gnueabihf/sysroot
GCC=$BR/lib/gcc/arm-rockchip-linux-gnueabihf/8.4.0
CXXI=$BR/arm-rockchip-linux-gnueabihf/include/c++/8.4.0
mkdir -p build
/usr/bin/clang++ --target=arm-linux-gnueabihf --sysroot="$SYS" \
  -mcpu=cortex-a17 -mfloat-abi=hard -mfpu=neon-vfpv4 -O2 -std=c++17 -fPIC -fvisibility=hidden \
  -I"$CXXI" -I"$CXXI/arm-rockchip-linux-gnueabihf" \
  -shared -o build/statetap.so statetap.cpp \
  -fuse-ld=/opt/homebrew/bin/arm-linux-gnueabihf-ld \
  -L"$SYS/lib" -B"$SYS/lib" -L"$SYS/usr/lib" -L"$GCC" -B"$GCC" \
  -Wl,-rpath-link,"$SYS/lib" -Wl,-rpath-link,"$SYS/usr/lib" -Wl,-rpath-link,"$GCC" -ldl
echo "built build/statetap.so ($(du -h build/statetap.so | cut -f1))"
/opt/homebrew/bin/arm-linux-gnueabihf-readelf -d build/statetap.so | grep -E "NEEDED|SONAME" || true
/opt/homebrew/bin/arm-linux-gnueabihf-nm -D --defined-only build/statetap.so | grep -E " T " || true
