# Schwarm SSP plugin, cross-compiled against TheTechnobear's SSP framework.
#
#   cmake -S ssp -B build-ssp -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain/xcSSP-appleclang.cmake
#   cmake --build build-ssp
#
# TB_SSP_ROOT points at a checkout of github.com/TheTechnobear/SSP (with submodules),
# KETTE_ROOT at Surge (formerly Kette; default ../../surge in this repository),
# which provides JUCE (his fork), the SSP SDK headers and the ssp:: base classes.
cmake_minimum_required(VERSION 3.15)
project(schwarm_ssp VERSION 0.1.0)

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

# Kette's core (seeded dice, WAV reader), then the engine
if (NOT KETTE_ROOT)
    if (DEFINED ENV{KETTE_ROOT})
        set(KETTE_ROOT $ENV{KETTE_ROOT})
    else ()
        set(KETTE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../surge)   # Surge, in this repository
    endif ()
endif ()
get_filename_component(KETTE_ROOT ${KETTE_ROOT} ABSOLUTE)
if (NOT EXISTS ${KETTE_ROOT}/core/CMakeLists.txt)
    message(FATAL_ERROR "Kette checkout not found at ${KETTE_ROOT} (set KETTE_ROOT)")
endif ()
add_subdirectory(${KETTE_ROOT}/core kette_core)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)

juce_add_plugin(HYPHA
        COMPANY_NAME "ahabzutun"
        DESCRIPTION "particle-network sampler"
        COPY_PLUGIN_AFTER_BUILD FALSE
        PLUGIN_MANUFACTURER_CODE AhZt
        PLUGIN_CODE Hyph
        FORMATS VST3
        VST3_AUTO_MANIFEST FALSE
        PRODUCT_NAME "hypha")

# TheTechnobear's common sources, listed relative to his plugin folders: rebase them on TB_SSP_ROOT
set(TB_COMMON ${TB_SSP_ROOT}/technobear/common)
include(${TB_COMMON}/CMakeLists.txt)
list(TRANSFORM COMMON_SRC REPLACE "^\\.\\./common" "${TB_COMMON}")

target_include_directories(HYPHA PRIVATE
        ${TB_COMMON}
        ${TB_SSP_ROOT}/external/readerwriterqueue)

target_sources(HYPHA
        PUBLIC
        Source/SSPApi.cpp
        PRIVATE
        Source/PluginEditor.cpp
        Source/PackBrowser.cpp
        Source/MakeView.cpp
        Source/PluginProcessor.cpp
        Source/CloudGL.cpp
        ${COMMON_SRC})

target_compile_definitions(HYPHA
        PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(HYPHA PRIVATE
        schwarm_core
        epoxy
        juce::juce_audio_utils)

# common/sspkit: StateLink, CpuMeter (shared by every module)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/sspkit/sspkit.cmake)
sspkit_add(HYPHA)

set_target_properties(HYPHA_VST3 PROPERTIES PREFIX "")
