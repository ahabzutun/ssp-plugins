# drumio: the shared clock / transport / notes / triggers of the drum plugins (see README.md).
# A plugin adds it with
#   add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/drumio drumio)
#   target_link_libraries(<PLUGIN> PRIVATE drumio)
# Desktop tests: cmake -S common/drumio/tests -B build-drumio && cmake --build build-drumio && ./build-drumio/drumio-tests
add_library(drumio STATIC src/DrumIO.cpp)
target_include_directories(drumio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(drumio PUBLIC cxx_std_17)
set_target_properties(drumio PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options(drumio PRIVATE -Wall -Wextra)
endif ()
