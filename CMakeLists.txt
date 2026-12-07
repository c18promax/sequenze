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
    core/GuideCues.cpp)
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

    target_compile_definitions(PlaybackCustom PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:PlaybackCustom,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="${CMAKE_PROJECT_VERSION}")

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

# Optional: end-to-end test of the audio engine with a fake device (needs JUCE, no sound card).
option(PBC_BUILD_ENGINE_TEST "Build the audio engine test" OFF)
if(PBC_BUILD_APP AND PBC_BUILD_ENGINE_TEST)
    juce_add_console_app(pbc_engine_test PRODUCT_NAME "pbc_engine_test")
    target_sources(pbc_engine_test PRIVATE tests/engine_test.cpp app/AudioEngine.cpp app/Transposer.cpp app/Library.cpp app/GuideAnalyzer.cpp app/MidiClock.cpp)
    target_include_directories(pbc_engine_test PRIVATE app)
    target_compile_definitions(pbc_engine_test PRIVATE PBC_HAS_WHISPER=$<BOOL:${PBC_WITH_WHISPER}> JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(pbc_engine_test PRIVATE pbc_core pbc_rubberband $<$<BOOL:${PBC_WITH_WHISPER}>:whisper>
        juce::juce_audio_devices juce::juce_audio_formats juce::juce_events juce::juce_gui_basics)
endif()
