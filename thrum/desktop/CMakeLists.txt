# Native desktop build: engine tests, offline renderer, CPU bench. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/thrum-tests
# KETTE_ROOT: Surge's folder (its core provides the dice and the WAV reader), default ../surge.
cmake_minimum_required(VERSION 3.15)
project(thrum_desktop CXX)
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

add_executable(thrum-tests tests.cpp)
target_link_libraries(thrum-tests PRIVATE thrum_core)

add_executable(thrum-render render.cpp)
target_link_libraries(thrum-render PRIVATE thrum_core)

add_executable(thrum-bench bench.cpp)
target_link_libraries(thrum-bench PRIVATE thrum_core)
