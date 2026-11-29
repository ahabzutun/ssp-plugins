# The SSP build every module shares: TheTechnobear's framework (JUCE, SSP SDK, ssp:: classes),
# Surge's core (kette_core: seeded dice; it brings common/audio), and ssp_plugin() for the plugin.
# A module's ssp/CMakeLists.txt:
#
#   cmake_minimum_required(VERSION 3.15)
#   project(<name>_ssp VERSION 0.1.0)
#   include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/cmake/ssp-plugin.cmake)
#   add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../core core)       # the module's engine
#   ssp_plugin(<TARGET> NAME <name> CODE <Abcd> DESCRIPTION "..."
#              SOURCES Source/PluginEditor.cpp ...                  # SSPApi.cpp is added
#              LIBS <name>_core ...)
#
# Build: scripts/build-ssp.sh (common/scripts/build-ssp.sh), which configures with
# -DCMAKE_TOOLCHAIN_FILE=toolchain/xcSSP-appleclang.cmake (a link to common/toolchain).
#
# TB_SSP_ROOT: a checkout of github.com/TheTechnobear/SSP (with submodules). Default: next to this
#              repository (or next to the module).
# KETTE_ROOT:  Surge (default <repo>/surge): its core gives kette_core.
include_guard(GLOBAL)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(AHZ_COMMON ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)  # <repo>/common
get_filename_component(AHZ_REPO ${AHZ_COMMON}/.. ABSOLUTE)

if (NOT TB_SSP_ROOT)
    if (DEFINED ENV{TB_SSP_ROOT})
        set(TB_SSP_ROOT $ENV{TB_SSP_ROOT})
    elseif (EXISTS ${AHZ_REPO}/../SSP-technobear)
        set(TB_SSP_ROOT ${AHZ_REPO}/../SSP-technobear)
    else ()
        set(TB_SSP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../SSP-technobear)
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

# Surge's core: kette_core (seeded dice; links common/audio's ahz)
if (NOT KETTE_ROOT)
    if (DEFINED ENV{KETTE_ROOT})
        set(KETTE_ROOT $ENV{KETTE_ROOT})
    else ()
        set(KETTE_ROOT ${AHZ_REPO}/surge)
    endif ()
endif ()
get_filename_component(KETTE_ROOT ${KETTE_ROOT} ABSOLUTE)
if (NOT EXISTS ${KETTE_ROOT}/core/CMakeLists.txt)
    message(FATAL_ERROR "Surge not found at ${KETTE_ROOT} (set KETTE_ROOT)")
endif ()
add_subdirectory(${KETTE_ROOT}/core kette_core)

include(${AHZ_COMMON}/sspkit/sspkit.cmake)

# ssp_plugin(<TARGET> NAME <name> CODE <Abcd> DESCRIPTION "..." SOURCES ... [LIBS ...])
#   the VST3 plugin <name>.so: TheTechnobear's common sources, Source/SSPApi.cpp + SOURCES,
#   juce_audio_utils + LIBS, common/sspkit (sspkit_add)
function(ssp_plugin target)
    cmake_parse_arguments(P "" "NAME;CODE;DESCRIPTION" "SOURCES;LIBS" ${ARGN})
    if (NOT P_NAME OR NOT P_CODE)
        message(FATAL_ERROR "ssp_plugin(${target}): NAME and CODE are needed")
    endif ()
    juce_add_plugin(${target}
            COMPANY_NAME "ahabzutun"
            DESCRIPTION "${P_DESCRIPTION}"
            COPY_PLUGIN_AFTER_BUILD FALSE
            PLUGIN_MANUFACTURER_CODE AhZt
            PLUGIN_CODE ${P_CODE}
            FORMATS VST3
            VST3_AUTO_MANIFEST FALSE
            PRODUCT_NAME "${P_NAME}")

    # TheTechnobear's common sources, listed relative to his plugin folders: rebase them on TB_SSP_ROOT
    set(TB_COMMON ${TB_SSP_ROOT}/technobear/common)
    include(${TB_COMMON}/CMakeLists.txt)
    list(TRANSFORM COMMON_SRC REPLACE "^\\.\\./common" "${TB_COMMON}")

    target_include_directories(${target} PRIVATE
            ${TB_COMMON}
            ${TB_SSP_ROOT}/external/readerwriterqueue)
    target_sources(${target}
            PUBLIC
            Source/SSPApi.cpp
            PRIVATE
            ${P_SOURCES}
            ${COMMON_SRC})
    target_compile_definitions(${target}
            PUBLIC
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(${target} PRIVATE ${P_LIBS} juce::juce_audio_utils)
    sspkit_add(${target})
    set_target_properties(${target}_VST3 PROPERTIES PREFIX "")
endfunction()
