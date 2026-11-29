# tmpl_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (Surge's seeded dice; it brings common/audio's ahz WAV + file helpers); the parent adds it first.
add_library(tmpl_core STATIC
        src/Engine.cpp
        src/Sound.cpp)
target_include_directories(tmpl_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(tmpl_core PUBLIC cxx_std_17)
target_link_libraries(tmpl_core PUBLIC kette_core)
set_target_properties(tmpl_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(tmpl_core PRIVATE -Wall -Wextra)
endif ()
