cmake_minimum_required(VERSION 3.22)

project(MixScopeMonitor VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(MixScopeMonitor
    COMPANY_NAME                "MixScope Audio"
    BUNDLE_ID                   "com.mixscope.monitor"
    PLUGIN_MANUFACTURER_CODE    Mxsc
    PLUGIN_CODE                 Msmn
    FORMATS                     VST3 AU
    PRODUCT_NAME                "MixScope Monitor"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Fx Analyzer Tools
    AU_MAIN_TYPE                kAudioUnitType_Effect)

target_sources(MixScopeMonitor PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_include_directories(MixScopeMonitor PRIVATE Source)

target_compile_definitions(MixScopeMonitor PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

if (MSVC)
    target_compile_options(MixScopeMonitor PRIVATE /utf-8)
endif()

target_link_libraries(MixScopeMonitor
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# DSP unit tests (no JUCE needed)
option(MIXSCOPE_BUILD_TESTS "Build DSP unit tests" ON)
if (MIXSCOPE_BUILD_TESTS)
    add_executable(mixscope_dsp_tests tests/test_dsp.cpp)
    target_include_directories(mixscope_dsp_tests PRIVATE Source)
    enable_testing()
    add_test(NAME dsp COMMAND mixscope_dsp_tests)
endif()
