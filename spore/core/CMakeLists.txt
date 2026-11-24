# spore_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (Surge's seeded dice and WAV reader); the parent adds it first.
add_library(spore_core STATIC
        src/Engine.cpp
        src/Map.cpp
        src/Analyse.cpp
        src/Freeze.cpp)
target_include_directories(spore_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(spore_core PUBLIC cxx_std_17)
target_link_libraries(spore_core PUBLIC kette_core)
set_target_properties(spore_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(spore_core PRIVATE -Wall -Wextra -ffast-math)
endif ()
