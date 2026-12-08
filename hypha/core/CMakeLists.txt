# schwarm_core: the engine as a static library, used by the desktop tools and the SSP plugin.
# Needs kette_core (seeded dice, WAV reader); the parent adds it first.
add_library(schwarm_core STATIC
        src/Engine.cpp
        src/Cloud.cpp
        src/Pack.cpp
        src/PackMaker.cpp)
target_include_directories(schwarm_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(schwarm_core PUBLIC cxx_std_17)
target_link_libraries(schwarm_core PUBLIC kette_core)
set_target_properties(schwarm_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    # -fno-math-errno: std::sqrt becomes the bare instruction, without a compare and branch after it
    # for errno (same results; on the SSP the compare stalls the pipeline)
    target_compile_options(schwarm_core PRIVATE -Wall -Wextra -fno-math-errno)
    # the cloud is drawing only: fast-math lets clang drop float traps and vectorise its loops
    set_source_files_properties(src/Cloud.cpp PROPERTIES COMPILE_OPTIONS "-ffast-math")
endif ()
