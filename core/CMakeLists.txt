# kette_core: the engine as a static library, used by the desktop tools and the SSP plugin.
add_library(kette_core STATIC
        src/Engine.cpp
        src/Preset.cpp
        src/Kit.cpp
        src/Performer.cpp
        src/KitMaker.cpp)
target_include_directories(kette_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(kette_core PUBLIC cxx_std_17)
set_target_properties(kette_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(kette_core PRIVATE -Wall -Wextra)
endif ()
