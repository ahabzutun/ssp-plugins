# Hypha SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/hypha.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(hypha_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

ssp_plugin(HYPHA
        NAME hypha
        CODE Hyph
        DESCRIPTION "particle-network sampler"
        SOURCES
        Source/PluginEditor.cpp
        Source/PackBrowser.cpp
        Source/MakeView.cpp
        Source/PluginProcessor.cpp
        Source/CloudGL.cpp
        LIBS
        schwarm_core
        epoxy)
