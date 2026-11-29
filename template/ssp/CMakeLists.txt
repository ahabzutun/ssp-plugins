# Tmpl SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#   scripts/build-ssp.sh   -> build-ssp/tmpl.so
# Everything every module shares (framework, kette_core, sspkit, the plugin target) is in
# common/cmake/ssp-plugin.cmake; this file says what is this module's own.
cmake_minimum_required(VERSION 3.15)
project(tmpl_ssp VERSION 0.1.0)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

ssp_plugin(TMPL
        NAME tmpl
        CODE Tmpc
        DESCRIPTION "TMPL_DESCRIPTION"
        SOURCES
        Source/MakeView.cpp
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        Source/SoundBrowser.cpp
        LIBS
        tmpl_core)
