# sora_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (Surge's seeded dice; it brings common/audio's ahz WAV + file helpers); the parent adds it first.
#
# Spectral.cpp is Sora's engine (STFT, per-channel freeze, layers and morph); Fft.cpp wraps pffft.
enable_language(C)

# pffft (vendored, BSD-style licence): the FFT behind sora/Fft.h
add_library(sora_pffft STATIC third_party/pffft/pffft.c)
target_include_directories(sora_pffft PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pffft)
set_target_properties(sora_pffft PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(sora_pffft PRIVATE -O3 -w)
endif ()

add_library(sora_core STATIC
        src/Fft.cpp
        src/Spectral.cpp)
target_include_directories(sora_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(sora_core PUBLIC cxx_std_17)
target_link_libraries(sora_core PUBLIC kette_core sora_pffft)
set_target_properties(sora_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(sora_core PRIVATE -Wall -Wextra)
    # constant divisions become multiplies, loops vectorise (ARMv7 VFP division is slow)
    set_source_files_properties(src/Spectral.cpp PROPERTIES COMPILE_OPTIONS "-ffast-math")
endif ()
