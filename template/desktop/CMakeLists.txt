# Native desktop build: engine tests + offline renderer. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/tmpl-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
cmake_minimum_required(VERSION 3.15)
project(tmpl_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(tmpl-tests tests.cpp)
target_link_libraries(tmpl-tests PRIVATE tmpl_core)

add_executable(tmpl-render render.cpp)
target_link_libraries(tmpl-render PRIVATE tmpl_core)
