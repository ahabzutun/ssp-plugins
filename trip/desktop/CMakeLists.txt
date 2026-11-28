# Native desktop build: engine tests, offline renderer, pack builder. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/trip-tests
# KETTE_ROOT: Surge's folder (its core provides the dice and the WAV reader), default ../surge.
cmake_minimum_required(VERSION 3.15)
project(trip_desktop CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()

if (NOT KETTE_ROOT)
    if (DEFINED ENV{KETTE_ROOT})
        set(KETTE_ROOT $ENV{KETTE_ROOT})
    else ()
        set(KETTE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../surge)
    endif ()
endif ()
add_subdirectory(${KETTE_ROOT}/core kette_core)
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
