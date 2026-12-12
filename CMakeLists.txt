cmake_minimum_required(VERSION 3.22)
project(IGNE VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(IG_BUILD_PLUGIN "Build the JUCE plugin" ON)
option(IG_BUILD_TESTS "Build the headless core tests" ON)
option(IG_BUILD_SNAPSHOT "Build the UI snapshot tool" OFF)
set(IG_JUCE_DIR "" CACHE PATH "Local JUCE checkout (fetched automatically when empty)")

# ---------------------------------------------------------------- çekirdek (JUCE'tan bağımsız)
add_library(ig_core STATIC core/Analysis.cpp)
target_include_directories(ig_core PUBLIC core)

if(IG_BUILD_TESTS)
    enable_testing()
    add_executable(ig_tests tests/test_core.cpp)
    target_link_libraries(ig_tests PRIVATE ig_core)
    add_test(NAME ig_tests COMMAND ig_tests)
endif()

# ---------------------------------------------------------------- eklenti
if(IG_BUILD_PLUGIN)
    if(IG_JUCE_DIR)
        add_subdirectory(${IG_JUCE_DIR} JUCE EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW ON)
        FetchContent_MakeAvailable(JUCE)
    endif()

    if(APPLE)
        set(IG_FORMATS VST3 AU)
    else()
        set(IG_FORMATS VST3)
    endif()

    juce_add_plugin(Igne
        COMPANY_NAME "Igne"
        BUNDLE_ID "com.igne.testrecord"
        PLUGIN_MANUFACTURER_CODE Igne
        PLUGIN_CODE Ig01
        FORMATS ${IG_FORMATS}
        PRODUCT_NAME "Igne"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Fx Analyzer
        AU_MAIN_TYPE kAudioUnitType_Effect)

    target_sources(Igne PRIVATE plugin/PluginProcessor.cpp plugin/PluginEditor.cpp)

    set(IG_DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_compile_definitions(Igne PUBLIC ${IG_DEFS})
    if(UNIX AND NOT APPLE)
        target_compile_definitions(Igne PUBLIC JUCE_ALSA=0 JUCE_JACK=0)
    endif()

    target_link_libraries(Igne
        PRIVATE
            ig_core
            juce::juce_audio_processors
            juce::juce_audio_utils
            juce::juce_gui_basics
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    if(IG_BUILD_SNAPSHOT)
        juce_add_console_app(IgneSnapshot PRODUCT_NAME "IgneSnapshot")
        target_sources(IgneSnapshot PRIVATE tools/snapshot.cpp plugin/PluginProcessor.cpp plugin/PluginEditor.cpp)
        target_include_directories(IgneSnapshot PRIVATE plugin)
        target_compile_definitions(IgneSnapshot PRIVATE JucePlugin_Name="Igne" ${IG_DEFS})
        if(UNIX AND NOT APPLE)
            target_compile_definitions(IgneSnapshot PRIVATE JUCE_ALSA=0 JUCE_JACK=0)
        endif()
        target_link_libraries(IgneSnapshot PRIVATE
            ig_core
            juce::juce_audio_processors
            juce::juce_audio_utils
            juce::juce_gui_basics
            juce::juce_recommended_config_flags)
    endif()
endif()
