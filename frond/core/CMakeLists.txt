# frond_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (Surge's seeded dice and WAV reader); the parent adds it first.
add_library(frond_core STATIC
        src/Engine.cpp
        src/Grow.cpp
        src/Mutate.cpp
        src/Macros.cpp
        src/Kits.cpp)
target_include_directories(frond_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(frond_core PUBLIC cxx_std_17)
target_link_libraries(frond_core PUBLIC kette_core)
set_target_properties(frond_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    # -ffast-math: on 32-bit ARM, clang only vectorises float loops (NEON) when denormals may be
    # flushed; the engine relies on no NaN / Inf tests, and flushed denormals are welcome in audio.
    target_compile_options(frond_core PRIVATE -Wall -Wextra -ffast-math)
endif ()
