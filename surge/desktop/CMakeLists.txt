# Native desktop build: engine tests + offline renderer. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/surge-tests
cmake_minimum_required(VERSION 3.15)
project(surge_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core (= this core)

add_executable(surge-tests tests.cpp)
target_link_libraries(surge-tests PRIVATE kette_core)

add_executable(surge-render render.cpp)
target_link_libraries(surge-render PRIVATE kette_core)

add_executable(surge-make make.cpp)
target_link_libraries(surge-make PRIVATE kette_core)
