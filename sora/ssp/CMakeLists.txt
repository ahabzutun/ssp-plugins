# Sora SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/sora.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(sora_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

ssp_plugin(SORA
        NAME sora
        CODE Sora
        DESCRIPTION "quad live spectral freeze and morph"
        SOURCES
        Source/FrostBrowser.cpp
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        LIBS
        sora_core)
