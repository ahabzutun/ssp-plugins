# Frond SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/frond.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(frond_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/drumio drumio)  # clock, transport, notes, triggers

ssp_plugin(FROND
        NAME frond
        CODE Frnd
        DESCRIPTION "fractal percussion machine: kick and snare with recursive bursts in a quad room"
        SOURCES
        Source/FrondGL.cpp
        Source/FrondGeometry.cpp
        Source/KitBrowser.cpp
        Source/MakeView.cpp
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        LIBS
        frond_core
        drumio
        epoxy)
