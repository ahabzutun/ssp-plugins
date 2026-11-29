# ahz_audio: WAV reading/writing and small file helpers shared by every module (see README.md).
# Surge's kette_core links it, so every module that links kette_core has it; any CMake project can
# also add it directly:
#   add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/audio ahz_audio)
# Desktop tests: cmake -S common/audio/tests -B build-audio && cmake --build build-audio && ./build-audio/audio-tests
if (TARGET ahz_audio)
    return()
endif ()
add_library(ahz_audio STATIC src/Wav.cpp src/Files.cpp)
target_include_directories(ahz_audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(ahz_audio PUBLIC cxx_std_17)
set_target_properties(ahz_audio PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(ahz_audio PRIVATE -Wall -Wextra)
endif ()
