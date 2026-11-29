# Native desktop build: engine tests, offline renderer, pack builder. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/trip-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
cmake_minimum_required(VERSION 3.15)
project(trip_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(trip-tests tests.cpp)
target_link_libraries(trip-tests PRIVATE trip_core)

add_executable(trip-render render.cpp)
target_link_libraries(trip-render PRIVATE trip_core)

add_executable(trip-pack pack.cpp)
target_link_libraries(trip-pack PRIVATE trip_core)

add_executable(trip-bench bench.cpp)
target_link_libraries(trip-bench PRIVATE trip_core)

add_executable(trip-stress stress.cpp)
target_link_libraries(trip-stress PRIVATE trip_core)
# glibc 2.32 on the SSP keeps threads in libpthread; CMake's Threads finds no flag there
if (CMAKE_CROSSCOMPILING)
    target_link_libraries(trip-stress PRIVATE pthread)
else ()
    find_package(Threads REQUIRED)
    target_link_libraries(trip-stress PRIVATE Threads::Threads)
endif ()
