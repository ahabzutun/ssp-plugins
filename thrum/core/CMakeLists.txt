# thrum_core: the compressor engine as a static library, used by the desktop tools and the SSP plugin.
# Links kette_core like every module of this repository (the parent adds it first).
add_library(thrum_core STATIC
        src/Compressor.cpp)
target_include_directories(thrum_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(thrum_core PUBLIC cxx_std_17)
target_link_libraries(thrum_core PUBLIC kette_core)
set_target_properties(thrum_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    # -ffast-math: constant divisions become multiplies (ARMv7 VFP division is slow), as in Spore/Frond
    target_compile_options(thrum_core PRIVATE -Wall -Wextra -ffast-math)
endif ()
