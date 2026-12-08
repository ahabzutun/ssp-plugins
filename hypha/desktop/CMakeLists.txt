# Native desktop build: engine tests + offline renderer. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/schwarm-tests
# Shared setup (C++17, Release, Surge's kette_core): common/cmake/desktop.cmake. KETTE_ROOT overrides Surge.
cmake_minimum_required(VERSION 3.15)
project(schwarm_desktop CXX)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/desktop.cmake)  # C++17, Release, kette_core
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(schwarm-tests tests.cpp)
target_link_libraries(schwarm-tests PRIVATE schwarm_core)

add_executable(schwarm-render render.cpp)
target_link_libraries(schwarm-render PRIVATE schwarm_core)

add_executable(schwarm-bench bench.cpp)
target_link_libraries(schwarm-bench PRIVATE schwarm_core)

add_executable(schwarm-prof prof.cpp)
target_link_libraries(schwarm-prof PRIVATE schwarm_core)

add_executable(schwarm-equiv equiv.cpp)
target_link_libraries(schwarm-equiv PRIVATE schwarm_core)

add_executable(schwarm-make make.cpp)
target_link_libraries(schwarm-make PRIVATE schwarm_core)

add_executable(schwarm-cloud cloud.cpp)
target_link_libraries(schwarm-cloud PRIVATE schwarm_core)
