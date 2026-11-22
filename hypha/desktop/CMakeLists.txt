# Native desktop build: engine tests + offline renderer. No JUCE, no SSP.
#   cmake -S desktop -B build-desktop && cmake --build build-desktop && ./build-desktop/schwarm-tests
# KETTE_ROOT: Surge's folder (its core provides the dice and the WAV reader), default ../surge.
cmake_minimum_required(VERSION 3.15)
project(schwarm_desktop CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()

if (NOT KETTE_ROOT)
    set(KETTE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../surge)   # Surge (formerly Kette), in this repository
endif ()
add_subdirectory(${KETTE_ROOT}/core kette_core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

add_executable(schwarm-tests tests.cpp)
target_link_libraries(schwarm-tests PRIVATE schwarm_core)

add_executable(schwarm-render render.cpp)
target_link_libraries(schwarm-render PRIVATE schwarm_core)

add_executable(schwarm-bench bench.cpp)
target_link_libraries(schwarm-bench PRIVATE schwarm_core)

add_executable(schwarm-make make.cpp)
target_link_libraries(schwarm-make PRIVATE schwarm_core)

add_executable(schwarm-cloud cloud.cpp)
target_link_libraries(schwarm-cloud PRIVATE schwarm_core)
