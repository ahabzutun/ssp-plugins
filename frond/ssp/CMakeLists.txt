# Frond SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#
#   cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain/xcSSP-appleclang.cmake
#   cmake --build build-ssp          (or simply: scripts/build-ssp.sh)
#
# TB_SSP_ROOT: a checkout of github.com/TheTechnobear/SSP (with submodules): JUCE (his fork),
#              the SSP SDK headers and the ssp:: base classes. Default: next to this repository.
# KETTE_ROOT:  Surge (default ../../surge in this repository): its core gives the seeded dice and
#              the WAV reader, its ssp/Source the shared StateLink.
cmake_minimum_required(VERSION 3.15)
project(frond_ssp VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT TB_SSP_ROOT)
    if (DEFINED ENV{TB_SSP_ROOT})
        set(TB_SSP_ROOT $ENV{TB_SSP_ROOT})
    else ()
        # next to this repository (ssp-plugins/<module>/ssp -> ../../../SSP-technobear), or next to the module
        if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../../SSP-technobear)
            set(TB_SSP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../SSP-technobear)
        else ()
            set(TB_SSP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../SSP-technobear)
        endif ()
    endif ()
endif ()
get_filename_component(TB_SSP_ROOT ${TB_SSP_ROOT} ABSOLUTE)
if (NOT EXISTS ${TB_SSP_ROOT}/technobear/common/ssp/BaseProcessor.h)
    message(FATAL_ERROR "TheTechnobear SSP checkout not found at ${TB_SSP_ROOT} (set TB_SSP_ROOT)")
endif ()
message("using TB_SSP_ROOT : ${TB_SSP_ROOT}")

# same definitions as TheTechnobear's top-level CMakeLists for an SSP build
add_subdirectory(${TB_SSP_ROOT}/juce juce)
string(TIMESTAMP TB_BUILD_DATE "%y%m%d")
add_definitions(-DTB_BUILD_DATE="${TB_BUILD_DATE}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DJUCE_DISABLE_JUCE_VERSION_PRINTING=1 -DTARGET_SSP=1 -DCOMPACT_UI_SCALE=2")

if (NOT KETTE_ROOT)
    if (DEFINED ENV{KETTE_ROOT})
        set(KETTE_ROOT $ENV{KETTE_ROOT})
    else ()
        set(KETTE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../surge)
    endif ()
endif ()
get_filename_component(KETTE_ROOT ${KETTE_ROOT} ABSOLUTE)
if (NOT EXISTS ${KETTE_ROOT}/core/CMakeLists.txt)
    message(FATAL_ERROR "Surge not found at ${KETTE_ROOT} (set KETTE_ROOT)")
endif ()
add_subdirectory(${KETTE_ROOT}/core kette_core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/drumio drumio)  # clock, transport, notes, triggers

juce_add_plugin(FROND
        COMPANY_NAME "ahabzutun"
        DESCRIPTION "fractal percussion machine: kick and snare with recursive bursts in a quad room"
        COPY_PLUGIN_AFTER_BUILD FALSE
        PLUGIN_MANUFACTURER_CODE AhZt
        PLUGIN_CODE Frnd
        FORMATS VST3
        VST3_AUTO_MANIFEST FALSE
        PRODUCT_NAME "frond")

# TheTechnobear's common sources, listed relative to his plugin folders: rebase them on TB_SSP_ROOT
set(TB_COMMON ${TB_SSP_ROOT}/technobear/common)
include(${TB_COMMON}/CMakeLists.txt)
list(TRANSFORM COMMON_SRC REPLACE "^\\.\\./common" "${TB_COMMON}")

target_include_directories(FROND PRIVATE
        ${TB_COMMON}
        ${TB_SSP_ROOT}/external/readerwriterqueue)

target_sources(FROND
        PUBLIC
        Source/SSPApi.cpp
        PRIVATE
        Source/FrondGL.cpp
        Source/KitBrowser.cpp
        Source/MakeView.cpp
        Source/PluginEditor.cpp
        Source/PluginMiniEditor.cpp
        Source/PluginProcessor.cpp
        ${COMMON_SRC})

target_compile_definitions(FROND
        PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(FROND PRIVATE
        frond_core
        drumio
        epoxy
        juce::juce_audio_utils)

# common/sspkit: StateLink, CpuMeter (shared by every module)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/sspkit/sspkit.cmake)
sspkit_add(FROND)

set_target_properties(FROND_VST3 PROPERTIES PREFIX "")
