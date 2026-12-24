cmake_minimum_required(VERSION 3.22)
project(RefTune VERSION 0.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MINGW)
    # GCC 13+ no longer pulls <cstring>/<cstdint> transitively; JUCE 8.0.4 relies on that.
    string(APPEND CMAKE_CXX_FLAGS " -include cstring -include cstdint -include cstdio -include cstdlib")
endif()

add_subdirectory(tools/JUCE804 ${CMAKE_BINARY_DIR}/JUCE)

juce_add_plugin(RefTune
    COMPANY_NAME "RefTune"
    BUNDLE_ID "com.reftune.reftune"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Rftn
    PLUGIN_CODE Rft1
    FORMATS VST3
    PRODUCT_NAME "RefTune")

target_sources(RefTune PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/AutoTuneEngine.cpp
    Source/VoiceFx.cpp
    Source/ReferenceAnalyzer.cpp)

if(WIN32)
    # Embeds a Common Controls 6 manifest so TaskDialogIndirect resolves inside the plugin DLL.
    # (Must be compiled into the final VST3 target, not the static shared-code library.)
    enable_language(RC)
    if(TARGET RefTune_VST3)
        target_sources(RefTune_VST3 PRIVATE Source/RefTune_manifest.rc)
    endif()
endif()

target_compile_definitions(RefTune
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_USE_MP3AUDIOFORMAT=1)

target_link_libraries(RefTune
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(MINGW)
    set(REFTUNE_MINGW_LIBS
        wininet winmm ws2_32 version shlwapi advapi32 user32
        dwmapi dbghelp comctl32 dxgi d2d1 d3d11 dcomp imm32
        ole32 oleaut32 uuid gdi32 shell32 comdlg32 rpcrt4 sapi)
    # RefTune is an INTERFACE library created by juce_add_plugin, so options must be INTERFACE.
    target_compile_options(RefTune INTERFACE -Wa,-mbig-obj)
    # Static libgcc/libstdc++/winpthread so the .vst3 has no MinGW runtime DLL dependencies.
    target_link_options(RefTune INTERFACE -static)
    # JUCE normally pulls these in through MSVC '#pragma comment(lib, ...)'.
    target_link_libraries(RefTune INTERFACE ${REFTUNE_MINGW_LIBS})
endif()

# Offline DSP checks (not part of the plugin; build explicitly with --target RefTuneEngineTest).
option(REFTUNE_BUILD_TESTS "Build offline DSP test executables" OFF)
if(REFTUNE_BUILD_TESTS)
    juce_add_console_app(RefTuneEngineTest PRODUCT_NAME "RefTuneEngineTest")
    target_sources(RefTuneEngineTest PRIVATE
        tests/EngineTest.cpp
        Source/AutoTuneEngine.cpp
        Source/VoiceFx.cpp
        Source/ReferenceAnalyzer.cpp
        Source/PluginProcessor.cpp
        tests/TestStubs.cpp)
    target_include_directories(RefTuneEngineTest PRIVATE Source)
    target_compile_definitions(RefTuneEngineTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_MODAL_LOOPS_PERMITTED=1 REFTUNE_TEST_NO_EDITOR=1)
    target_link_libraries(RefTuneEngineTest PRIVATE
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_audio_basics
        juce::juce_core)
    if(MINGW)
        target_compile_options(RefTuneEngineTest PRIVATE -Wa,-mbig-obj)
        target_link_options(RefTuneEngineTest PRIVATE -static)
        target_link_libraries(RefTuneEngineTest PRIVATE ${REFTUNE_MINGW_LIBS})
    endif()
endif()
