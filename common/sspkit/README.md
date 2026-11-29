# sspkit

SSP-side code shared by every module in this repository. One copy here; modules never keep their own.

| file | what |
|---|---|
| `StateLink.h/.cpp` | reports the loaded content and all parameters to the Pi's grid macros and recalls them (UDP port 47140 or SysEx); see *Architecture → State link* |
| `CpuMeter.h` | processBlock time / block duration, 1 s average + 2 s peak, drawn in the title line |
| `sspkit.cmake` | `sspkit_add(<target>)`: include path + sources |

Use it from a module's `ssp/CMakeLists.txt`, after `juce_add_plugin`:

```cmake
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/sspkit/sspkit.cmake)
sspkit_add(MYPLUGIN)
```

The cross-compile toolchain lives in `common/toolchain/`; each module's `toolchain/xcSSP-appleclang.cmake`
is a symlink to it, so `-DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake` still works.

Change a file here and every module picks it up on its next build: rebuild them all
(`for m in surge hypha spore frond trip thrum; do (cd $m && scripts/build-ssp.sh); done`).
