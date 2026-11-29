# Trip SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/trip.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(trip_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

ssp_plugin(TRIP
        NAME trip
        CODE Trip
        DESCRIPTION "4-channel field recording morpher"
        SOURCES
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        LIBS
        trip_core)

# unwind tables, so the crash log's backtrace gets past the first frame on ARM
target_compile_options(TRIP PRIVATE -funwind-tables)
target_compile_options(trip_core PRIVATE -funwind-tables)
