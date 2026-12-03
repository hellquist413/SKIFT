cmake_minimum_required(VERSION 3.22)
project(SKIFT VERSION 1.0.0)

# 1. Setup
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
if(NOT DEFINED JUCE_ROOT)
    if(WIN32)
        set(JUCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE")
    else()
        set(JUCE_ROOT /Applications/JUCE)
    endif()
endif()
set(JUCE_ROOT "${JUCE_ROOT}" CACHE PATH "Path to the JUCE framework")
# The JUCE version the releases are built with (.github/workflows/release.yml uses the same tag)
set(SKIFT_JUCE_TAG "9.0.6" CACHE STRING "JUCE tag fetched when JUCE_ROOT has no JUCE")

# Static MSVC runtime: the .exe/.vst3 run without the VC++ Redistributable installed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(APPLE)
    set(SYNTH_FORMATS VST3 AU Standalone)
else()
    set(SYNTH_FORMATS VST3 Standalone)
endif()

# 2. Load JUCE: from JUCE_ROOT when it holds a JUCE checkout, otherwise fetched at configure time, so a
# fresh clone builds with nothing but CMake and a compiler installed
if(EXISTS "${JUCE_ROOT}/CMakeLists.txt")
    add_subdirectory(${JUCE_ROOT} JUCE)
else()
    message(STATUS "No JUCE in ${JUCE_ROOT}: fetching JUCE ${SKIFT_JUCE_TAG}")
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG ${SKIFT_JUCE_TAG}
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()

# CLAP is optional and off by default: configure with -DSKIFT_BUILD_CLAP=ON to build it. JUCE has no
# CLAP format of its own, so the free-audio wrapper (MIT) adds one. It is fetched at configure time,
# pinned to an exact commit, and brings the CLAP headers and helpers along as submodules.
option(SKIFT_BUILD_CLAP "Also build a CLAP plugin (fetches clap-juce-extensions)" OFF)
if(SKIFT_BUILD_CLAP)
    include(FetchContent)
    FetchContent_Declare(clap_juce_extensions
        GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
        GIT_TAG 3837f4a6ed2ab0ba46aba69ae5b7041c7c64ce74   # main, 2026-11-17 (clap 1.2.10, JUCE 9 support)
    )
    FetchContent_MakeAvailable(clap_juce_extensions)
endif()

# 3. Create the Plugin Target
# App icon of the Standalone. Windows icons fill their canvas, macOS icons keep the grid margin; sources are the .svg beside each .png
if(WIN32)
    set(SKIFT_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/Resources/skift-icon-win.png")
else()
    set(SKIFT_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/Resources/skift-icon.png")
endif()
juce_add_plugin(SKIFT
    COMPANY_NAME "Hellquist Music"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    PLUGIN_CODE "SYNF"
    PLUGIN_MANUFACTURER_CODE "Hell"
    PRODUCT_NAME "SKIFT"   # PLUGIN_CODE and the manufacturer code stay as they are, so hosts keep finding SKIFT in saved projects
    BUNDLE_ID "com.HellquistMusic.SKIFT"
    FORMATS ${SYNTH_FORMATS}
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_VST3_CATEGORY "Instrument"
    PLUGIN_AU_MAIN_TYPE "aumu"
    ICON_BIG "${SKIFT_APP_ICON}"
)

# 4. Add Source Files EXPLICITLY (The Fix)
# We use target_sources to force these files into the build.
target_sources(SKIFT PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessorParameters.cpp
    Source/PluginProcessorSequencers.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/SynthSound.h
    Source/SynthVoice.h
    Source/SynthSound.cpp
    Source/SynthVoice.cpp

    # Data
    Source/Data/AdsrData.cpp
    Source/Data/AdsrData.h
    Source/Data/AppPaths.h
    Source/Data/ArpDivisions.h
    Source/Data/ArpSeqPresets.h
    Source/Data/BarMeter.h
    Source/Data/FxChain.cpp
    Source/Data/FxChain.h
    Source/Data/FxPresets.cpp
    Source/Data/FxPresets.h
    Source/Data/GlitchStepEngine.cpp
    Source/Data/GlitchStepEngine.h
    Source/Data/LfoData.cpp
    Source/Data/LfoData.h
    Source/Data/MacroAutomation.h
    Source/Data/ParameterHistory.h
    Source/Data/ParameterLookupCache.h
    Source/Data/VoiceRenderPool.cpp
    Source/Data/VoiceRenderPool.h
    Source/Data/NumberText.h
    Source/Data/SampleBank.h
    Source/Data/SeqClip.h
    Source/Data/SeqScores.h
    Source/Data/SeqScoresBallade.h
    Source/Data/Microtuning.cpp
    Source/Data/Microtuning.h
    Source/Data/ModulationMatrix.h
    Source/Data/MultiFilter.cpp
    Source/Data/MultiFilter.h
    Source/Data/OscData.cpp
    Source/Data/OscData.h
    Source/Data/WaveformCapture.cpp
    Source/Data/WaveformCapture.h
    Source/Data/WavetableBank.cpp
    Source/Data/WavetableBank.h

    # Presets
    Source/Presets/PresetManager.cpp
    Source/Presets/PresetManager.h

    # UI
    Source/UI/AdsrComponent.cpp
    Source/UI/AdsrComponent.h
    Source/UI/DonateComponent.h
    Source/UI/FilterComponent.cpp
    Source/UI/FilterComponent.h
    Source/UI/FxComponent.cpp
    Source/UI/FxComponent.h
    Source/UI/LfoComponent.cpp
    Source/UI/LfoComponent.h
    Source/UI/LfoComponentSequencers.cpp
    Source/UI/LockButton.h
    Source/UI/MapButton.h
    Source/UI/PresetBrowserComponent.cpp
    Source/UI/PresetBrowserComponent.h
    Source/UI/OscComponent.cpp
    Source/UI/OscComponent.h
    Source/UI/SeqPianoRoll.cpp
    Source/UI/SeasonalDecor.h
    Source/UI/SeqPianoRoll.h
    Source/UI/SettingsComponent.cpp
    Source/UI/SettingsComponent.h
    Source/UI/SignalFlowComponent.cpp
    Source/UI/SignalFlowComponent.h
    Source/UI/StepperComboBox.h
    Source/UI/HardwareSkin.h
    Source/UI/SkinKeyboard.h
    Source/UI/Theme.h
    Source/UI/UiFrameRate.h
    Source/UI/UpdateCheck.h
    Source/UI/WaveformVisualizerComponent.cpp
    Source/UI/WaveformVisualizerComponent.h
)

# 5. Link Libraries
target_compile_definitions(SKIFT PUBLIC
    JUCE_VST3_CAN_REPLACE_VST2=0
    # macOS: draw through JUCE's Metal layer, which keeps scattered repaint areas apart instead of
    # merging them into one bounding rectangle (the backlight glow redraws only the gaps between cards)
    JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1
)

# The Christmas theme's moss texture (ambientCG Moss002, CC0), baked with its light: see SeasonalDecor.h
juce_add_binary_data(SkiftAssets
    HEADER_NAME SkiftAssets.h
    NAMESPACE SkiftAssets
    SOURCES
        Resources/moss_albedo.jpg
        Resources/moss_height.jpg
)

target_link_libraries(SKIFT PRIVATE
    SkiftAssets
    juce::juce_dsp
    juce::juce_audio_utils
    juce::juce_audio_devices
)
juce_generate_juce_header(SKIFT)

# 6. CLAP (only with SKIFT_BUILD_CLAP): builds the target SKIFT_CLAP (SKIFT.clap) beside the other formats
if(SKIFT_BUILD_CLAP)
    clap_juce_extensions_plugin(TARGET SKIFT
        CLAP_ID "com.hellquistmusic.skift"
        CLAP_FEATURES instrument synthesizer stereo)
endif()

# 7. Checks (only with SKIFT_BUILD_TESTS): the programs in Tests/ built against the plugin code, run with ctest.
#    PresetCheck plays every factory preset and fails on silence, non-finite output, clipping or endless tails;
#    SeqClipCheck covers the SEQ clip; SessionCheck feeds damaged sessions and preset files; MultiCoreCheck checks that
#    MULTI-CORE VOICES sounds the same as rendering in turn. SeqTrace is built but not run by ctest: it writes a log to diff by hand
#    before and after a change to the sequencer (see Tests/run_seq_trace.sh).
option(SKIFT_BUILD_TESTS "Build the checks in Tests/ and register them with ctest" OFF)
if(SKIFT_BUILD_TESTS)
    enable_testing()
    set(SKIFT_PRESET_CHECK_SHARDS 4 CACHE STRING "Number of ctest entries the preset check is split into")

    foreach(check PresetCheck SeqClipCheck SessionCheck MultiCoreCheck SeqTrace)
        add_executable(${check} Tests/${check}.cpp)
        target_include_directories(${check} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Source"
            "$<TARGET_PROPERTY:SKIFT,INCLUDE_DIRECTORIES>")
        target_compile_definitions(${check} PRIVATE "$<TARGET_PROPERTY:SKIFT,COMPILE_DEFINITIONS>")
        target_compile_features(${check} PRIVATE cxx_std_20)
        target_link_libraries(${check} PRIVATE SKIFT SkiftAssets)
    endforeach()

    math(EXPR lastShard "${SKIFT_PRESET_CHECK_SHARDS} - 1")
    foreach(shard RANGE ${lastShard})
        add_test(NAME preset_check_${shard} COMMAND PresetCheck ${shard} ${SKIFT_PRESET_CHECK_SHARDS})
    endforeach()
    add_test(NAME seq_clip_check COMMAND SeqClipCheck)
    add_test(NAME session_check COMMAND SessionCheck)
    add_test(NAME multi_core_check COMMAND MultiCoreCheck)
endif()
