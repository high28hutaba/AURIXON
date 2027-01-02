cmake_minimum_required(VERSION 3.22)
if(CMAKE_HOST_APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()
project(AURIXON LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 14)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

if(NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "This build config targets macOS and Linux. Windows uses plugin/builds/vs17.")
endif()

set(juce_code plugin/JuceLibraryCode)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/${juce_code}/JucePluginDefines.h" version_define REGEX "^ +#define JucePlugin_VersionString ")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" AURIXON_VERSION "${version_define}")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/${juce_code}/JucePluginDefines.h" version_code_define REGEX "^ +#define JucePlugin_VersionCode ")
string(REGEX MATCH "0x[0-9a-fA-F]+" AURIXON_VERSION_CODE "${version_code_define}")
if(NOT AURIXON_VERSION OR NOT AURIXON_VERSION_CODE)
    message(FATAL_ERROR "Could not read the AURIXON version")
endif()

set(juce_modules
    audio_basics audio_devices audio_formats audio_processors audio_utils
    core data_structures dsp events graphics gui_basics gui_extra opengl)
set(juce_suffix cpp)
if(APPLE)
    enable_language(OBJCXX)
    set(juce_suffix mm)
endif()
foreach(module IN LISTS juce_modules)
    list(APPEND juce_sources "${juce_code}/include_juce_${module}.${juce_suffix}")
endforeach()

add_library(aurixon_config INTERFACE)
include(cmake/AurixonRust.cmake)
target_link_libraries(aurixon_config INTERFACE aurixon_rust)
target_compile_features(aurixon_config INTERFACE cxx_std_14)
target_compile_definitions(aurixon_config INTERFACE
    AURIXON_PORTABLE_FACTORY=1 NO_AUTH=1 INTEL_IPP=0 JUCE_OPENGL3=1 JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_VST3_EMULATE_VST2_CLASSIC_PRESETS=0
    JUCE_APP_VERSION=${AURIXON_VERSION} JUCE_APP_VERSION_HEX=${AURIXON_VERSION_CODE}
    JucePlugin_Build_VST=0 JucePlugin_Build_AUv3=0
    JucePlugin_Build_RTAS=0 JucePlugin_Build_AAX=0 JucePlugin_Build_Unity=0)
target_include_directories(aurixon_config INTERFACE
    ${juce_code} third_party/JUCE/modules
    third_party/JUCE/modules/juce_audio_processors/format_types/VST3_SDK
    third_party src/common src/common/wavetable src/plugin
    src/interface/editor_components src/interface/editor_sections src/interface/look_and_feel
    src/interface/wavetable src/interface/wavetable/editors src/interface/wavetable/overlays
    src/synthesis/synth_engine src/synthesis/effects src/synthesis/filters src/synthesis/framework
    src/synthesis/lookups src/synthesis/modulators src/synthesis/modules
    src/synthesis/producers src/synthesis/utilities)

if(APPLE)
    foreach(framework IN ITEMS
            Accelerate AppKit AudioToolbox AudioUnit AVFoundation Carbon Cocoa CoreAudio CoreAudioKit
            CoreFoundation CoreGraphics CoreImage CoreMedia CoreMIDI CoreServices CoreText CoreVideo
            Foundation ImageIO IOKit Metal OpenGL QuartzCore Security SystemConfiguration)
        find_library(AURIXON_${framework} NAMES ${framework} REQUIRED)
        target_link_libraries(aurixon_config INTERFACE "${AURIXON_${framework}}")
    endforeach()
    find_library(AURIXON_CURL NAMES curl REQUIRED)
    target_link_libraries(aurixon_config INTERFACE "${AURIXON_CURL}")
    target_compile_definitions(aurixon_config INTERFACE GL_SILENCE_DEPRECATION=1)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(AURIXON_LINUX REQUIRED IMPORTED_TARGET alsa freetype2 libcurl fftw3f
        gl x11 xext xinerama xrandr xcursor)
    find_package(Threads REQUIRED)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(aurixon_config INTERFACE PkgConfig::AURIXON_LINUX Threads::Threads OpenSSL::Crypto ${CMAKE_DL_LIBS})
    target_compile_definitions(aurixon_config INTERFACE LINUX=1)
endif()

set_source_files_properties(src/common/preset_randomizer.cpp PROPERTIES COMPILE_OPTIONS "-std=c++17")
add_library(aurixon_shared OBJECT
    src/common/preset_randomizer.cpp
    src/unity_build/common.cpp
    src/unity_build/interface_editor_components.cpp
    src/unity_build/interface_editor_sections.cpp
    src/unity_build/interface_editor_sections2.cpp
    src/unity_build/interface_look_and_feel.cpp
    src/unity_build/interface_wavetable.cpp
    src/unity_build/plugin.cpp
    src/unity_build/synthesis.cpp
    ${juce_code}/BinaryData.cpp
    ${juce_code}/include_juce_audio_plugin_client_utils.cpp
    ${juce_sources})
target_link_libraries(aurixon_shared PRIVATE aurixon_config)
target_compile_definitions(aurixon_shared PRIVATE JucePlugin_Build_VST3=1 JucePlugin_Build_Standalone=1
    JucePlugin_Build_AU=$<BOOL:${APPLE}>
    JUCE_SHARED_CODE=1)
set_target_properties(aurixon_shared PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)

add_library(aurixon_vst3 MODULE ${juce_code}/include_juce_audio_plugin_client_VST3.cpp)
if(APPLE)
    target_sources(aurixon_vst3 PRIVATE ${juce_code}/include_juce_audio_plugin_client_VST_utils.mm)
endif()
target_link_libraries(aurixon_vst3 PRIVATE aurixon_config aurixon_shared)
target_compile_definitions(aurixon_vst3 PRIVATE JucePlugin_Build_VST3=1 JucePlugin_Build_Standalone=0 JucePlugin_Build_AU=0)
set_target_properties(aurixon_vst3 PROPERTIES PREFIX "" OUTPUT_NAME "AURIXON"
    CXX_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)

add_executable(aurixon_standalone ${juce_code}/include_juce_audio_plugin_client_Standalone.cpp)
target_link_libraries(aurixon_standalone PRIVATE aurixon_config aurixon_shared)
target_compile_definitions(aurixon_standalone PRIVATE JucePlugin_Build_VST3=0 JucePlugin_Build_Standalone=1 JucePlugin_Build_AU=0)
set_target_properties(aurixon_standalone PROPERTIES OUTPUT_NAME "AURIXON")

set(AURIXON_PRODUCTS "${CMAKE_BINARY_DIR}/artifacts")
if(APPLE)
    set(vst3_bundle "${AURIXON_PRODUCTS}/AURIXON.vst3/Contents")
    set(app_bundle "${AURIXON_PRODUCTS}/AURIXON.app/Contents")
    set_target_properties(aurixon_vst3 PROPERTIES SUFFIX "" LIBRARY_OUTPUT_DIRECTORY "${vst3_bundle}/MacOS")
    set_target_properties(aurixon_standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_bundle}/MacOS")
    set(AURIXON_PACKAGE_TYPE BNDL)
    set(AURIXON_BUNDLE_ID audio.vial.synth)
    configure_file(cmake/AurixonInfo.plist.in "${vst3_bundle}/Info.plist" @ONLY)
    set(AURIXON_PACKAGE_TYPE APPL)
    set(AURIXON_BUNDLE_ID audio.vial.synth.standalone)
    configure_file(cmake/AurixonInfo.plist.in "${app_bundle}/Info.plist" @ONLY)

    set(au_bundle "${AURIXON_PRODUCTS}/AURIXON.component/Contents")
    add_library(aurixon_au MODULE
        ${juce_code}/include_juce_audio_plugin_client_AU_1.mm
        ${juce_code}/include_juce_audio_plugin_client_AU_2.mm)
    target_link_libraries(aurixon_au PRIVATE aurixon_config aurixon_shared)
    target_compile_definitions(aurixon_au PRIVATE JucePlugin_Build_VST3=0 JucePlugin_Build_Standalone=0
        JucePlugin_Build_AU=1 JucePlugin_AUExportPrefix=aurixon JucePlugin_AUExportPrefixQuoted="aurixon")
    set_target_properties(aurixon_au PROPERTIES PREFIX "" SUFFIX "" OUTPUT_NAME "AURIXON"
        LIBRARY_OUTPUT_DIRECTORY "${au_bundle}/MacOS"
        CXX_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
    math(EXPR AURIXON_AU_VERSION "${AURIXON_VERSION_CODE}")
    configure_file(cmake/AurixonComponentInfo.plist.in "${au_bundle}/Info.plist" @ONLY)
else()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" architecture)
    if(architecture MATCHES "^(x86_64|amd64)$")
        set(architecture x86_64)
    elseif(architecture MATCHES "^(aarch64|arm64)$")
        set(architecture aarch64)
    else()
        message(FATAL_ERROR "Unsupported Linux VST3 architecture: ${architecture}")
    endif()
    set_target_properties(aurixon_vst3 PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${AURIXON_PRODUCTS}/AURIXON.vst3/Contents/${architecture}-linux")
    set_target_properties(aurixon_standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${AURIXON_PRODUCTS}")
    target_link_options(aurixon_vst3 PRIVATE "LINKER:--no-undefined")
endif()
