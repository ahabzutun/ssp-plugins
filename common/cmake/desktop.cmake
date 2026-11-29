# The native desktop build every module shares (tests, renders, makers; no JUCE, no SSP): C++17,
# Release by default, and Surge's core (kette_core: seeded dice; it brings common/audio).
# A module's desktop/CMakeLists.txt:
#
#   cmake_minimum_required(VERSION 3.15)
#   project(<name>_desktop CXX)
#   include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)
#   add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)
#   add_executable(<name>-tests tests.cpp) ...
#
# KETTE_ROOT: Surge (default <repo>/surge).
include_guard(GLOBAL)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()

if (NOT KETTE_ROOT)
    if (DEFINED ENV{KETTE_ROOT})
        set(KETTE_ROOT $ENV{KETTE_ROOT})
    else ()
        set(KETTE_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../surge)
    endif ()
endif ()
get_filename_component(KETTE_ROOT ${KETTE_ROOT} ABSOLUTE)
add_subdirectory(${KETTE_ROOT}/core kette_core)
