# trip_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (Surge's seeded dice and WAV reader); the parent adds it first.
add_library(trip_core STATIC
        src/Degrade.cpp
        src/Engine.cpp
        src/LoopBuilder.cpp
        src/Pack.cpp
        src/PackMaker.cpp
        src/Stream.cpp
        src/Wav.cpp)
target_include_directories(trip_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(trip_core PUBLIC cxx_std_17)
target_link_libraries(trip_core PUBLIC kette_core)
set_target_properties(trip_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(trip_core PRIVATE -Wall -Wextra)
endif ()
if (CMAKE_CROSSCOMPILING)
    # on the SSP: constant divisions become multiplies (ARMv7 VFP division is slow), as in Spore.
    # Not on the desktop, where the tests check for NaNs.
    target_compile_options(trip_core PRIVATE -ffast-math)
endif ()
