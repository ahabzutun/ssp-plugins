# Spore SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/spore.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(spore_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

ssp_plugin(SPORE
        NAME spore
        CODE Spor
        DESCRIPTION "spectral-spatial voice: 64 partials moving through a quad room"
        SOURCES
        Source/MakeView.cpp
        Source/MapBrowser.cpp
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        LIBS
        spore_core)
