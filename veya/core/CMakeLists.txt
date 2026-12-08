# veya_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (it brings common/audio's ahz WAV + file helpers); the parent adds it first.
#
# Lane.cpp is Veya's spectral retune (asymmetric STFT, peaks, phase-locked moves), Engine.cpp its
# four lanes, Tuning.cpp the tunings, Warp.cpp the warp curve, Scala.cpp tuning files. The FFT is Sora's (sora/Fft.h over vendored pffft), built from
# SORA_ROOT so there is one copy of it in the repo.
enable_language(C)
set(SORA_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../sora CACHE PATH "Sora module (its Fft wrapper and pffft)")

if (NOT TARGET sora_pffft)
    add_library(sora_pffft STATIC ${SORA_ROOT}/core/third_party/pffft/pffft.c)
    target_include_directories(sora_pffft PUBLIC ${SORA_ROOT}/core/third_party/pffft)
    set_target_properties(sora_pffft PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if (NOT MSVC)
        target_compile_options(sora_pffft PRIVATE -O3 -w)
    endif ()
endif ()

add_library(veya_core STATIC
        src/Engine.cpp
        src/Lane.cpp
        src/Tuning.cpp
        src/Warp.cpp
        src/Scala.cpp
        ${SORA_ROOT}/core/src/Fft.cpp)
target_include_directories(veya_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${SORA_ROOT}/core/include)
target_compile_features(veya_core PUBLIC cxx_std_17)
target_link_libraries(veya_core PUBLIC kette_core sora_pffft)
set_target_properties(veya_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(veya_core PRIVATE -Wall -Wextra)
    # constant divisions become multiplies, loops vectorise (ARMv7 VFP division is slow)
    set_source_files_properties(src/Lane.cpp PROPERTIES COMPILE_OPTIONS "-ffast-math")
endif ()
