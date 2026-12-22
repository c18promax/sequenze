cmake_minimum_required(VERSION 3.22)
if(NOT PBC_VERSION)
    set(PBC_VERSION "0.9.0")
endif()
project(PlaybackCustom VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# --- Core: tempo map, song model, jump planner, LTC. No dependencies. -----------
add_library(pbc_core STATIC
    core/TempoMap.cpp
    core/Song.cpp
    core/Parts.cpp
    core/Jump.cpp
    core/Ltc.cpp
    core/Click.cpp
    core/ClickSamples.cpp
    core/Pad.cpp
    core/Resampler.cpp
    core/Loudness.cpp
    core/GridDetect.cpp
    core/Cues.cpp
    core/GuideCues.cpp
    core/VoiceCommands.cpp)
target_include_directories(pbc_core PUBLIC core)

option(PBC_BUILD_TESTS "Build the unit tests" ON)
if(PBC_BUILD_TESTS)
    enable_testing()
    add_executable(pbc_tests tests/test_main.cpp)
    target_link_libraries(pbc_tests PRIVATE pbc_core)
    add_test(NAME core COMMAND pbc_tests)
endif()

# --- JUCE application ---------------------------------------------------------------
option(PBC_BUILD_APP "Build the JUCE application" OFF)
if(PBC_BUILD_APP)
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)

    # Rubber Band (pitch shift for the prepared key versions). GPL v2, or a commercial licence
    # from Particular Programs if the app is ever distributed as closed source.
    FetchContent_Declare(rubberband
        GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
        GIT_TAG v4.0.0
        GIT_SHALLOW ON)
    FetchContent_GetProperties(rubberband)
    if(NOT rubberband_POPULATED)
        FetchContent_Populate(rubberband)
    endif()
    add_library(pbc_rubberband STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
    target_include_directories(pbc_rubberband PUBLIC ${rubberband_SOURCE_DIR})
    set_target_properties(pbc_rubberband PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(pbc_rubberband PRIVATE /w /O2)
        target_compile_definitions(pbc_rubberband PRIVATE _USE_MATH_DEFINES NOMINMAX)
    else()
        target_compile_options(pbc_rubberband PRIVATE -w -O2)
    endif()
    if(APPLE)
        target_link_libraries(pbc_rubberband PUBLIC "-framework Accelerate")
    endif()

    # whisper.cpp: offline speech recognition of the guide track (structure from "Verse", "Chorus"...).
    # MIT licence. CPU only (Accelerate on Mac): the model is small and the analysis runs once per song.
    option(PBC_WITH_WHISPER "Recognise the guide track cues with whisper.cpp" ON)
    if(PBC_WITH_WHISPER)
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
        set(GGML_METAL OFF CACHE BOOL "" FORCE)
        set(GGML_CUDA OFF CACHE BOOL "" FORCE)
        set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
        if(NOT APPLE)
            set(GGML_NATIVE OFF CACHE BOOL "" FORCE)   # the build runs on other PCs too
        endif()
        FetchContent_Declare(whisper
            GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
            GIT_TAG v1.7.5
            GIT_SHALLOW ON)
        FetchContent_MakeAvailable(whisper)
    endif()

    juce_add_binary_data(pbc_fonts SOURCES
        app/fonts/BarlowSemiCondensed-Medium.ttf
        app/fonts/BarlowSemiCondensed-SemiBold.ttf
        app/fonts/BarlowSemiCondensed-Bold.ttf
        app/fonts/IBMPlexMono-SemiBold.ttf
        app/fonts/Inter-Medium.ttf
        app/fonts/Inter-SemiBold.ttf
        app/fonts/Inter-Bold.ttf)

    juce_add_binary_data(pbc_guidekit NAMESPACE GuideKitData HEADER_NAME GuideKitData.h SOURCES
        app/guidekit/1.flac
        app/guidekit/2.flac
        app/guidekit/3.flac
        app/guidekit/4.flac
        app/guidekit/5.flac
        app/guidekit/6.flac
        app/guidekit/7.flac
        app/guidekit/Acapella.flac
        app/guidekit/Breakdown.flac
        app/guidekit/Bridge.flac
        app/guidekit/Bridge_1.flac
        app/guidekit/Bridge_2.flac
        app/guidekit/Bridge_3.flac
        app/guidekit/Bridge_4.flac
        app/guidekit/Chorus.flac
        app/guidekit/Chorus_1.flac
        app/guidekit/Chorus_2.flac
        app/guidekit/Chorus_3.flac
        app/guidekit/Chorus_4.flac
        app/guidekit/Ending.flac
        app/guidekit/Exhortation.flac
        app/guidekit/Instrumental.flac
        app/guidekit/Interlude.flac
        app/guidekit/Intro.flac
        app/guidekit/Outro.flac
        app/guidekit/Post_Chorus.flac
        app/guidekit/Pre_Chorus.flac
        app/guidekit/Pre_Chorus_1.flac
        app/guidekit/Pre_Chorus_2.flac
        app/guidekit/Pre_Chorus_3.flac
        app/guidekit/Pre_Chorus_4.flac
        app/guidekit/Rap.flac
        app/guidekit/Refrain.flac
        app/guidekit/Solo.flac
        app/guidekit/Tag.flac
        app/guidekit/Turnaround.flac
        app/guidekit/Vamp.flac
        app/guidekit/Verse.flac
        app/guidekit/Verse_1.flac
        app/guidekit/Verse_2.flac
        app/guidekit/Verse_3.flac
        app/guidekit/Verse_4.flac
        app/guidekit/Verse_5.flac
        app/guidekit/Verse_6.flac)

    juce_add_gui_app(PlaybackCustom
        PRODUCT_NAME "Sequenze"
        COMPANY_NAME "Matteo"
        BUNDLE_ID "com.c18promax.sequenze"
        VERSION "${PBC_VERSION}"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/app/icon/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE
        # macOS must never "nap" the app behind MainStage: its timers plan the arrangement's jumps
        PLIST_TO_MERGE "<plist><dict><key>NSAppSleepDisabled</key><true/><key>LSAppNapIsDisabled</key><true/></dict></plist>")

    target_sources(PlaybackCustom PRIVATE
        app/Main.cpp
        app/MainComponent.cpp
        app/SettingsView.cpp
        app/AudioEngine.cpp
        app/Peaks.cpp
        app/TimelineComponent.cpp
        app/SectionBar.cpp
        app/MixerComponent.cpp
        app/Transposer.cpp
        app/Ui.cpp
        app/Library.cpp
        app/SetlistPanel.cpp
        app/MidiClock.cpp
        app/GuideAnalyzer.cpp)

    if(PBC_WITH_WHISPER)
        target_link_libraries(PlaybackCustom PRIVATE whisper)
        target_compile_definitions(PlaybackCustom PRIVATE PBC_HAS_WHISPER=1)
    endif()

    # Mac: draw only what changed. Without this, macOS joins the clock (top left), the playhead and the meters
    # (bottom right) into one rectangle: the whole window drawn again at every step of the playhead
    if(APPLE)
        target_compile_definitions(PlaybackCustom PRIVATE JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1)
    endif()

    target_compile_definitions(PlaybackCustom PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:PlaybackCustom,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="${PBC_VERSION}")

    # Windows: ASIO needs the Steinberg SDK (check its licence). Pass -DPBC_ASIO_SDK_DIR=<path>
    set(PBC_ASIO_SDK_DIR "" CACHE PATH "Path to the Steinberg ASIO SDK (optional, Windows)")
    if(WIN32 AND PBC_ASIO_SDK_DIR)
        target_compile_definitions(PlaybackCustom PRIVATE JUCE_ASIO=1)
        target_include_directories(PlaybackCustom PRIVATE "${PBC_ASIO_SDK_DIR}/common")
    endif()

    target_link_libraries(PlaybackCustom
        PRIVATE
            pbc_core
            pbc_rubberband
            pbc_fonts
            pbc_guidekit
            juce::juce_audio_utils
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_events
            juce::juce_gui_basics
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
endif()

# Optional, for development: the end-to-end test of the audio engine (a fake device, no sound card) and the
# benchmark of the whole app (CPU per thread, stalls of the interface, screenshots).
option(PBC_BUILD_ENGINE_TEST "Build the audio engine test" OFF)
option(PBC_BUILD_BENCH "Build the benchmark" OFF)
set(PBC_APP_SOURCES app/AudioEngine.cpp app/Peaks.cpp app/TimelineComponent.cpp app/SectionBar.cpp app/MixerComponent.cpp
    app/Transposer.cpp app/Ui.cpp app/Library.cpp app/SetlistPanel.cpp app/MidiClock.cpp app/GuideAnalyzer.cpp)
function(pbc_dev_target name) # the same flags for both, so the compiler cache builds JUCE once
    juce_add_console_app(${name} PRODUCT_NAME "${name}")
    target_sources(${name} PRIVATE ${ARGN} ${PBC_APP_SOURCES})
    target_include_directories(${name} PRIVATE app)
    target_compile_definitions(${name} PRIVATE PBC_HAS_WHISPER=$<BOOL:${PBC_WITH_WHISPER}> JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_APPLICATION_NAME_STRING="Sequenze" JUCE_APPLICATION_VERSION_STRING="dev")
    target_link_libraries(${name} PRIVATE pbc_core pbc_rubberband pbc_fonts pbc_guidekit $<$<BOOL:${PBC_WITH_WHISPER}>:whisper>
        juce::juce_audio_utils juce::juce_audio_devices juce::juce_audio_formats juce::juce_events juce::juce_gui_basics)
endfunction()
if(PBC_BUILD_APP AND PBC_BUILD_ENGINE_TEST)
    pbc_dev_target(pbc_engine_test tests/engine_test.cpp)
endif()
if(PBC_BUILD_APP AND PBC_BUILD_BENCH)
    set(PBC_BENCH_SOURCES tests/ui_bench.cpp) # includes MainComponent.cpp
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/app/SettingsView.cpp") # (older versions can be measured too)
        list(APPEND PBC_BENCH_SOURCES app/SettingsView.cpp)
    endif()
    pbc_dev_target(pbc_ui_bench ${PBC_BENCH_SOURCES})
    option(PBC_BENCH_RECTS "Mac: draw every changed area on its own" ON)
    if(APPLE AND PBC_BENCH_RECTS)
        target_compile_definitions(pbc_ui_bench PRIVATE JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1)
    endif()
endif()
