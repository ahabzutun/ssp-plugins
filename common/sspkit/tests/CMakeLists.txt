# Tests for sspkit's plain-C++ parts (HandOver, ShiftKeys, Housekeeper):
#   cmake -S common/sspkit/tests -B build-sspkit -G Ninja && cmake --build build-sspkit
#   ./build-sspkit/sspkit-tests && ./build-sspkit/sspkit-tests-asan && ./build-sspkit/sspkit-tests-tsan
cmake_minimum_required(VERSION 3.15)
project(sspkit_tests CXX)
set(CMAKE_CXX_STANDARD 17)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif ()
find_package(Threads REQUIRED)

function(sspkit_test name)
    add_executable(${name} tests.cpp)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
    target_link_libraries(${name} PRIVATE Threads::Threads)
    if (CMAKE_CROSSCOMPILING)
        target_link_libraries(${name} PRIVATE pthread)  # as trip-stress: the SSP toolchain's Threads is empty
    endif ()
    if (ARGN)
        target_compile_options(${name} PRIVATE -fsanitize=${ARGN} -fno-omit-frame-pointer)
        target_link_options(${name} PRIVATE -fsanitize=${ARGN})
    endif ()
endfunction()

sspkit_test(sspkit-tests)
if (NOT CMAKE_CROSSCOMPILING)
    sspkit_test(sspkit-tests-asan address)
    sspkit_test(sspkit-tests-tsan thread)
endif ()
