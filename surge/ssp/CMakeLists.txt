# Surge (formerly Kette) SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/surge.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(surge_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
# Surge's core is kette_core, added by ssp-plugin.cmake
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/drumio drumio)  # clock, transport, notes, triggers

ssp_plugin(SURGE
        NAME surge
        CODE Srge
        DESCRIPTION "chain-reaction drum machine"
        SOURCES
        Source/PluginEditor.cpp
        Source/KitBrowser.cpp
        Source/BoxView.cpp
        Source/PatternBrowser.cpp
        Source/MakeView.cpp
        Source/WireView.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        LIBS
        kette_core
        drumio)
