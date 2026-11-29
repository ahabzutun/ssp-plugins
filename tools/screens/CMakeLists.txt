# Renders a module's browser / maker screens on the Mac (not the SSP): see README.md and main.cpp.
#   tools/screens/render.sh <module> [out-dir] [tree]
cmake_minimum_required(VERSION 3.22)
project(screens VERSION 0.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_BUILD_TYPE Release)
if (NOT TB_SSP_ROOT)
    set(TB_SSP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../SSP-technobear)
endif ()
get_filename_component(TB_SSP_ROOT ${TB_SSP_ROOT} ABSOLUTE)
add_subdirectory(${TB_SSP_ROOT}/juce juce)

# the module's ssp sources, with /media/BOOT pointed at /tmp/BOOT (card.py), in copies only
set(SRCDIR ${CMAKE_BINARY_DIR}/src)
file(GLOB ORIG ${REPO}/${MOD}/ssp/Source/*.cpp ${REPO}/${MOD}/ssp/Source/*.h)
set(SRC "")
foreach (f ${ORIG})
    get_filename_component(n ${f} NAME)
    file(READ ${f} text)
    string(REPLACE "/media/BOOT" "/tmp/BOOT" text "${text}")
    if (n STREQUAL "CrashLog.h")  # Trip's crash logger is Linux-only (ucontext): not needed here
        set(text "#pragma once\nnamespace crashlog {\ninline void install() {}\ninline void uninstall() {}\n}\n")
    endif ()
    file(WRITE ${SRCDIR}/${n} "${text}")
    if (n MATCHES "\\.cpp$" AND NOT n MATCHES "^(SSPApi|FrondGL|CloudGL)\\.cpp$")
        list(APPEND SRC ${SRCDIR}/${n})
    endif ()
endforeach ()

add_subdirectory(${REPO}/surge/core kette_core)
if (NOT MOD STREQUAL "surge")
    add_subdirectory(${REPO}/${MOD}/core core)
endif ()
if (MOD STREQUAL "surge" OR MOD STREQUAL "frond")
    add_subdirectory(${REPO}/common/drumio drumio)
endif ()

set(TB_COMMON ${TB_SSP_ROOT}/technobear/common)
include(${TB_COMMON}/CMakeLists.txt)
list(TRANSFORM COMMON_SRC REPLACE "^\\.\\./common" "${TB_COMMON}")
file(GLOB KIT_SRC ${REPO}/common/sspkit/*.cpp)

juce_add_console_app(screens PRODUCT_NAME screens)
target_sources(screens PRIVATE main.cpp glstubs.cpp ${SRC} ${COMMON_SRC} ${KIT_SRC})
target_include_directories(screens PRIVATE ${SRCDIR} ${REPO}/common/sspkit ${TB_COMMON}
                                           ${TB_SSP_ROOT}/external/readerwriterqueue)
# what juce_add_plugin and the modules' CMakeLists would define
target_compile_definitions(screens PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 COMPACT_UI_SCALE=2
        TB_BUILD_DATE="screens" JucePlugin_Name="${MOD}" JucePlugin_Desc="${MOD}"
        JucePlugin_Manufacturer="ahabzutun" JucePlugin_VersionString="0.1" JucePlugin_IsSynth=0
        JucePlugin_WantsMidiInput=1 JucePlugin_ProducesMidiOutput=1 JucePlugin_IsMidiEffect=0
        SCREENS_MOD_${MOD}=1)
set(CORE ${MOD}_core)
if (MOD STREQUAL "surge")
    set(CORE kette_core drumio)
elseif (MOD STREQUAL "hypha")
    set(CORE schwarm_core)
elseif (MOD STREQUAL "frond")
    set(CORE frond_core drumio)
elseif (MOD STREQUAL "template")
    set(CORE tmpl_core)
endif ()
target_link_libraries(screens PRIVATE ${CORE} juce::juce_audio_utils juce::juce_gui_basics juce::juce_opengl)
