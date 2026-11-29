# Native desktop build: engine tests + offline renderer. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/spore-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
cmake_minimum_required(VERSION 3.15)
project(spore_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(spore-tests tests.cpp)
target_link_libraries(spore-tests PRIVATE spore_core)

add_executable(spore-render render.cpp)
target_link_libraries(spore-render PRIVATE spore_core)

add_executable(spore-bench bench.cpp)
target_link_libraries(spore-bench PRIVATE spore_core)

add_executable(spore-analyse analyse.cpp)
target_link_libraries(spore-analyse PRIVATE spore_core)
