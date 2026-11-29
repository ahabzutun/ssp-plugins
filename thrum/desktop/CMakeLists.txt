# Native desktop build: engine tests, offline renderer, CPU bench. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/thrum-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
cmake_minimum_required(VERSION 3.15)
project(thrum_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(thrum-tests tests.cpp)
target_link_libraries(thrum-tests PRIVATE thrum_core)

add_executable(thrum-render render.cpp)
target_link_libraries(thrum-render PRIVATE thrum_core)

add_executable(thrum-bench bench.cpp)
target_link_libraries(thrum-bench PRIVATE thrum_core)
