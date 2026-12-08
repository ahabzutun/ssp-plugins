# Native desktop build: engine tests, offline renderer, CPU bench. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/veya-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
# For the SSP (bench on the module):
#   cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/toolchain/xcSSP-appleclang.cmake
cmake_minimum_required(VERSION 3.15)
project(veya_desktop C CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(veya-tests tests.cpp)
target_link_libraries(veya-tests PRIVATE veya_core)

add_executable(veya-render render.cpp)
target_link_libraries(veya-render PRIVATE veya_core)

add_executable(veya-bench bench.cpp)
target_link_libraries(veya-bench PRIVATE veya_core)

# where a frame's time goes: the engine built again with VEYA_PROFILE timers
add_executable(veya-prof prof.cpp ../core/src/Engine.cpp ../core/src/Lane.cpp ../core/src/Tuning.cpp ../core/src/Warp.cpp ../core/src/Scala.cpp ${SORA_ROOT}/core/src/Fft.cpp)
target_compile_definitions(veya-prof PRIVATE VEYA_PROFILE)
target_include_directories(veya-prof PRIVATE ../core/include ${SORA_ROOT}/core/include)
target_link_libraries(veya-prof PRIVATE sora_pffft)
set_source_files_properties(../core/src/Lane.cpp TARGET_DIRECTORY veya-prof PROPERTIES COMPILE_OPTIONS "-ffast-math")
