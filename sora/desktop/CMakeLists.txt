# Native desktop build: engine tests, offline renderer, CPU bench. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/sora-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
# For the SSP (bench on the module):
#   cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake
cmake_minimum_required(VERSION 3.15)
project(sora_desktop C CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(sora-tests tests.cpp)
target_link_libraries(sora-tests PRIVATE sora_core)

add_executable(sora-render render.cpp)
target_link_libraries(sora-render PRIVATE sora_core)

add_executable(sora-bench bench.cpp)
target_link_libraries(sora-bench PRIVATE sora_core)

add_executable(sora-levels levels.cpp)
target_link_libraries(sora-levels PRIVATE sora_core)

add_executable(sora-probe probe.cpp)
target_link_libraries(sora-probe PRIVATE sora_core)

add_executable(sora-residual residual.cpp)
target_link_libraries(sora-residual PRIVATE sora_core)

add_executable(sora-prof prof.cpp)
target_link_libraries(sora-prof PRIVATE sora_core)

add_executable(sora-frost frost.cpp)
target_link_libraries(sora-frost PRIVATE sora_core)

add_executable(sora-fftbench fftbench.c)
target_link_libraries(sora-fftbench PRIVATE sora_pffft m)

add_executable(sora-fftsplit fftsplit.cpp)
target_link_libraries(sora-fftsplit PRIVATE sora_core)

add_executable(sora-scene scene.cpp)
target_link_libraries(sora-scene PRIVATE sora_core)
