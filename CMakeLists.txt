cmake_minimum_required(VERSION 3.22)

project(Vox2Midi VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# JUCE: use a local checkout in ./JUCE if present, otherwise download it.
# ---------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.4
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

option(VOX2MIDI_BUILD_TESTS "Build the DSP test runner" ON)
option(VOX2MIDI_TESTS_ONLY "Only build the DSP test runner" OFF)

if(NOT VOX2MIDI_TESTS_ONLY)

# ---------------------------------------------------------------------------
# The plugin: VST3 + Standalone app
# ---------------------------------------------------------------------------
juce_add_plugin(Vox2Midi
    COMPANY_NAME                 "Vox2Midi"
    BUNDLE_ID                    "com.vox2midi.vox2midi"
    PLUGIN_MANUFACTURER_CODE     Vx2m
    PLUGIN_CODE                  V2md
    FORMATS                      VST3 Standalone
    PRODUCT_NAME                 "Vox2Midi"
    IS_SYNTH                     FALSE
    NEEDS_MIDI_INPUT             FALSE
    NEEDS_MIDI_OUTPUT            TRUE
    IS_MIDI_EFFECT               FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS  FALSE
    COPY_PLUGIN_AFTER_BUILD      FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT   "Vox2Midi listens to audio input to turn it into MIDI."
    VST3_CATEGORIES              Fx Analyzer)

target_sources(Vox2Midi PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/MidiFileUtils.cpp
    Source/OfflineConverter.cpp
    Source/WinVirtualMidi.cpp
    Source/Take.cpp
    Source/ui/TakeView.cpp
    Source/ui/TempoBar.cpp
    Source/ui/DrumPad.cpp
    Source/ui/BeatSequencer.cpp
    Source/ui/AudioClip.cpp)

target_include_directories(Vox2Midi PRIVATE Source)

target_compile_definitions(Vox2Midi PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

# Our own standalone app class (unmutes the input, see the file for details)
target_sources(Vox2Midi_Standalone PRIVATE Source/StandaloneApp.cpp)
target_include_directories(Vox2Midi_Standalone PRIVATE Source)

# ASIO (Windows standalone): needs Steinberg's ASIO SDK, which can't be redistributed.
# Unzip it to ./asiosdk, or pass -DVOX2MIDI_ASIO_SDK_DIR=<path>. Without it the app
# still builds, with WASAPI / DirectSound only.
if(WIN32)
    set(VOX2MIDI_ASIO_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/asiosdk" CACHE PATH "Path to the Steinberg ASIO SDK")
    if(EXISTS "${VOX2MIDI_ASIO_SDK_DIR}/common/iasiodrv.h")
        message(STATUS "Vox2Midi: ASIO enabled (${VOX2MIDI_ASIO_SDK_DIR})")
        # ASIO SDK 2.3.5+ declares ASIOInt32 as int32_t, but JUCE passes long*.
        # Both are 32-bit on Windows, so use a copy of the headers with the old typedef.
        set(_asio_compat "${CMAKE_BINARY_DIR}/asio_compat")
        file(GLOB _asio_headers "${VOX2MIDI_ASIO_SDK_DIR}/common/*.h")
        file(COPY ${_asio_headers} DESTINATION "${_asio_compat}")
        file(READ "${_asio_compat}/asio.h" _asio_h)
        string(REPLACE "typedef int32_t ASIOInt32;" "typedef long ASIOInt32; // Vox2Midi: JUCE expects long (same size on Windows)" _asio_h "${_asio_h}")
        file(WRITE "${_asio_compat}/asio.h" "${_asio_h}")
        target_compile_definitions(Vox2Midi PUBLIC JUCE_ASIO=1)
        target_include_directories(Vox2Midi PUBLIC "${_asio_compat}")
    else()
        message(STATUS "Vox2Midi: ASIO SDK not found at ${VOX2MIDI_ASIO_SDK_DIR}, building without ASIO")
    endif()
endif()

target_link_libraries(Vox2Midi
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

endif()

# ---------------------------------------------------------------------------
# Headless test runner for the detection engines
# ---------------------------------------------------------------------------
if(VOX2MIDI_BUILD_TESTS)
    juce_add_console_app(Vox2MidiTests PRODUCT_NAME "Vox2MidiTests")
    target_sources(Vox2MidiTests PRIVATE Tests/EngineTests.cpp Source/Take.cpp Source/MidiFileUtils.cpp)
    target_include_directories(Vox2MidiTests PRIVATE Source Tests)
    target_compile_definitions(Vox2MidiTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(Vox2MidiTests
        PRIVATE juce::juce_audio_basics juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # End-to-end: offline converter + hosting the built VST3
    juce_add_console_app(Vox2MidiHostTests PRODUCT_NAME "Vox2MidiHostTests")
    target_sources(Vox2MidiHostTests PRIVATE
        Tests/HostTests.cpp
        Source/OfflineConverter.cpp
        Source/MidiFileUtils.cpp
        Source/Take.cpp)
    target_include_directories(Vox2MidiHostTests PRIVATE Source Tests)
    target_compile_definitions(Vox2MidiHostTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(Vox2MidiHostTests
        PRIVATE juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

    # The real processor + editor, driven with test audio (links the plugin's shared code)
    if(NOT VOX2MIDI_TESTS_ONLY)
        juce_add_console_app(Vox2MidiUiTests PRODUCT_NAME "Vox2MidiUiTests")
        target_sources(Vox2MidiUiTests PRIVATE Tests/UiTests.cpp)
        target_include_directories(Vox2MidiUiTests PRIVATE Source Tests $<TARGET_PROPERTY:Vox2Midi,INCLUDE_DIRECTORIES>)
        target_compile_definitions(Vox2MidiUiTests PRIVATE $<TARGET_PROPERTY:Vox2Midi,COMPILE_DEFINITIONS>)
        target_link_libraries(Vox2MidiUiTests PRIVATE Vox2Midi)
    endif()
endif()
