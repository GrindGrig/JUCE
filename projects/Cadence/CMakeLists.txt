# Cadence - a lyrics writing plug-in (VST3 / AU / Standalone) that uses Claude.
#
# Build (from this directory):
#   cmake -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#
# The JUCE checkout two levels up is used automatically. To use a different
# JUCE checkout pass -DJUCE_DIR=/path/to/JUCE.

cmake_minimum_required(VERSION 3.22)

project(CADENCE VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT TARGET juce::juce_core)
    set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Path to the JUCE checkout")
    add_subdirectory("${JUCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/JUCE")
endif()

# The shared Cicada look used by all our plug-ins
if(NOT TARGET cicada_ui)
    juce_add_module("${CMAKE_CURRENT_SOURCE_DIR}/../shared/cicada_ui")
endif()

juce_add_plugin(Cadence
    COMPANY_NAME "Cicada"
    BUNDLE_ID com.cicada.cadence
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE
    NEEDS_CURL TRUE
    PLUGIN_MANUFACTURER_CODE Ccda
    PLUGIN_CODE Cdnc
    VST3_CATEGORIES Fx Tools
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "Cadence")

# The web UI: one self-contained page served to the plug-in's web view
juce_add_binary_data(CadenceAssets
    NAMESPACE CadenceAssets
    SOURCES Resources/cadence.html)

target_sources(Cadence
    PRIVATE
        Source/AudioTools.cpp
        Source/ClaudeClient.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp)

target_compile_definitions(Cadence
    PUBLIC
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=1
        JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Cadence
    PRIVATE
        CadenceAssets
        juce::juce_audio_utils
        juce::juce_gui_extra
        cicada_ui
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

option(CADENCE_BUILD_TESTS "Build the offline test runner" OFF)

if(CADENCE_BUILD_TESTS)
    juce_add_console_app(CadenceTests PRODUCT_NAME "CadenceTests" NEEDS_CURL TRUE)
    target_sources(CadenceTests
        PRIVATE
            Tests/TestMain.cpp
            Source/AudioTools.cpp
            Source/ClaudeClient.cpp)
    target_include_directories(CadenceTests PRIVATE Source)
    target_compile_definitions(CadenceTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=1 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(CadenceTests
        PRIVATE
            juce::juce_audio_formats
            juce::juce_events
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
endif()
