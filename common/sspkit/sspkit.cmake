# common/sspkit: SSP-side building blocks shared by every module (JUCE + TheTechnobear's framework).
#
#   include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/sspkit/sspkit.cmake)
#   sspkit_add(<juce plugin target>)
#
# Adds the include path (so "StateLink.h", "CpuMeter.h" ... resolve) and compiles StateLink.cpp,
# ListBrowser.cpp and WavPicker.cpp into the plugin. Call it after juce_add_plugin.

set(SSPKIT_DIR ${CMAKE_CURRENT_LIST_DIR})

function(sspkit_add target)
    target_include_directories(${target} PRIVATE ${SSPKIT_DIR})
    target_sources(${target} PRIVATE ${SSPKIT_DIR}/StateLink.cpp ${SSPKIT_DIR}/ListBrowser.cpp
                                     ${SSPKIT_DIR}/WavPicker.cpp)
endfunction()
