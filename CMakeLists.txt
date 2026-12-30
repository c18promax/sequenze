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
    core/BasePad.cpp
    core/Resampler.cpp
    core/Loudness.cpp
    core/GridDetect.cpp
    core/TapGrid.cpp
    core/Tags.cpp
    core/Keys.cpp
    core/Cues.cpp
    core/GuideCues.cpp
    core/VoiceCommands.cpp
    core/VoiceIntent.cpp)
target_include_directories(pbc_core PUBLIC core)

# "Sequenze Libera": the same app with a free engine for the keys (Signalsmith Stretch, MIT) in place of Rubber Band.
# It lives beside Sequenze: its own name, library and settings (copied from there the first time).
option(PBC_FREE_PITCH "Signalsmith Stretch instead of Rubber Band" OFF)
if(PBC_FREE_PITCH)
    set(PBC_APP_NAME "Sequenze Libera")
    set(PBC_BUNDLE_ID "com.c18promax.sequenze.libera")
    set(PBC_TRANSPOSER app/TransposerFree.cpp app/Access.cpp app/Cloud.cpp app/Shelf.cpp third_party/monocypher/monocypher.c)
    target_include_directories(pbc_core PUBLIC third_party/monocypher)
    target_compile_definitions(pbc_core PUBLIC PBC_FREE_PITCH=1)
else()
    set(PBC_APP_NAME "Sequenze")
    set(PBC_BUNDLE_ID "${PBC_BUNDLE_ID}")
    set(PBC_TRANSPOSER app/TransposerRubberBand.cpp)
endif()
target_compile_definitions(pbc_core PUBLIC PBC_APP_NAME="${PBC_APP_NAME}")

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

    if(PBC_FREE_PITCH)
    # Signalsmith Stretch and its FFT, in this repository (with a correction for the low notes): MIT, also in a
    # closed or paid app. Headers only.
    add_library(pbc_stretch INTERFACE)
    target_include_directories(pbc_stretch SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith)
    if(MSVC)
        target_compile_definitions(pbc_stretch INTERFACE _USE_MATH_DEFINES NOMINMAX)
    endif()
    else()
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
    add_library(pbc_stretch STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
    target_include_directories(pbc_stretch PUBLIC ${rubberband_SOURCE_DIR})
    set_target_properties(pbc_stretch PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(pbc_stretch PRIVATE /w /O2)
        target_compile_definitions(pbc_stretch PRIVATE _USE_MATH_DEFINES NOMINMAX)
    else()
        target_compile_options(pbc_stretch PRIVATE -w -O2)
    endif()
    if(APPLE)
        target_link_libraries(pbc_stretch PUBLIC "-framework Accelerate")
    endif()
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
        app/fonts/Inter-Bold.ttf
        app/fonts/HankenGrotesk-Medium.ttf
        app/fonts/HankenGrotesk-SemiBold.ttf
        app/fonts/HankenGrotesk-Bold.ttf)

    if(PBC_FREE_PITCH)
        # Two generated voices (ElevenLabs), English and Italian, in place of the kit of Sequenze
        file(GLOB PBC_VOICE_EN CONFIGURE_DEPENDS app/voci/en/*.flac)
        file(GLOB PBC_VOICE_IT CONFIGURE_DEPENDS app/voci/it/*.flac)
        juce_add_binary_data(pbc_voice_en NAMESPACE VoiceEn HEADER_NAME VoiceEn.h SOURCES ${PBC_VOICE_EN})
        juce_add_binary_data(pbc_voice_it NAMESPACE VoiceIt HEADER_NAME VoiceIt.h SOURCES ${PBC_VOICE_IT})
        add_library(pbc_guidekit INTERFACE)
        target_link_libraries(pbc_guidekit INTERFACE pbc_voice_en pbc_voice_it)
    else()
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
    endif()

    set(PBC_DOCUMENTS DOCUMENT_EXTENSIONS sequenza)
    if(PBC_FREE_PITCH)
        set(PBC_DOCUMENTS) # the files stay with Sequenze
    endif()
    juce_add_gui_app(PlaybackCustom
        PRODUCT_NAME "${PBC_APP_NAME}"
        COMPANY_NAME "Matteo"
        BUNDLE_ID "${PBC_BUNDLE_ID}"
        VERSION "${PBC_VERSION}"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/app/icon/icon.png"
        ${PBC_DOCUMENTS} # a double click on the file of a song opens it here
        MICROPHONE_PERMISSION_ENABLED TRUE # only asked for when the voice commands are switched on
        MICROPHONE_PERMISSION_TEXT "Sequenze ascolta i comandi a voce, solo mentre tieni premuto il pedale o il tasto V."
        # macOS must never "nap" the app behind MainStage: its timers plan the arrangement's jumps
        PLIST_TO_MERGE "<plist><dict><key>NSAppSleepDisabled</key><true/><key>LSAppNapIsDisabled</key><true/></dict></plist>")

    if(APPLE)
        enable_language(OBJCXX)
        set(PBC_FULLSCREEN app/FullScreen.mm)
    else()
        set(PBC_FULLSCREEN app/FullScreen_other.cpp)
    endif()
    target_sources(PlaybackCustom PRIVATE
        app/Main.cpp
        ${PBC_FULLSCREEN}
        app/MainComponent.cpp
        app/SettingsView.cpp
        app/MenuBar.cpp
        app/Controls.cpp
        app/MapMode.cpp
        app/AudioEngine.cpp
        app/Disk.cpp
        app/Peaks.cpp
        app/TimelineComponent.cpp
        app/SectionBar.cpp
        app/MixerComponent.cpp
        app/Transposer.cpp
        ${PBC_TRANSPOSER}
        app/Ui.cpp
        app/AppIcon.cpp
        app/Library.cpp
        app/SongInfo.cpp
        app/SetlistPanel.cpp
        app/MidiClock.cpp
        app/GuideAnalyzer.cpp
        app/VoiceRecognizer.cpp
        app/VoiceInput.cpp)

    if(PBC_WITH_WHISPER)
        target_link_libraries(PlaybackCustom PRIVATE whisper)
        target_compile_definitions(PlaybackCustom PRIVATE PBC_HAS_WHISPER=1)
    endif()

    target_compile_definitions(PlaybackCustom PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:PlaybackCustom,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="${PBC_VERSION}")

    # Mac: only the small areas that changed are drawn (the default way draws the rectangle around all of them:
    # while playing that is most of the window, at every frame)
    target_compile_definitions(PlaybackCustom PRIVATE $<$<PLATFORM_ID:Darwin>:JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1>)

    option(PBC_SELFTEST "The app covers the screen by itself, writes what it did and quits (for GitHub's Macs)" OFF)
    if(PBC_SELFTEST)
        target_compile_definitions(PlaybackCustom PRIVATE PBC_SELFTEST=1)
    endif()

    # Windows: ASIO needs the Steinberg SDK (check its licence). Pass -DPBC_ASIO_SDK_DIR=<path>
    set(PBC_ASIO_SDK_DIR "" CACHE PATH "Path to the Steinberg ASIO SDK (optional, Windows)")
    if(WIN32 AND PBC_ASIO_SDK_DIR)
        target_compile_definitions(PlaybackCustom PRIVATE JUCE_ASIO=1)
        target_include_directories(PlaybackCustom PRIVATE "${PBC_ASIO_SDK_DIR}/common")
    endif()

    target_link_libraries(PlaybackCustom
        PRIVATE
            pbc_core
            pbc_stretch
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
set(PBC_APP_SOURCES app/AudioEngine.cpp app/Disk.cpp app/Peaks.cpp app/TimelineComponent.cpp app/SectionBar.cpp app/MixerComponent.cpp
    app/Transposer.cpp ${PBC_TRANSPOSER} app/Ui.cpp
        app/AppIcon.cpp app/Library.cpp app/SongInfo.cpp app/SetlistPanel.cpp app/MidiClock.cpp app/GuideAnalyzer.cpp
    app/VoiceRecognizer.cpp app/VoiceInput.cpp)
function(pbc_dev_target name) # the same flags for both, so the compiler cache builds JUCE once
    juce_add_console_app(${name} PRODUCT_NAME "${name}")
    target_sources(${name} PRIVATE ${ARGN} ${PBC_APP_SOURCES})
    target_include_directories(${name} PRIVATE app)
    target_compile_definitions(${name} PRIVATE PBC_HAS_WHISPER=$<BOOL:${PBC_WITH_WHISPER}> JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_APPLICATION_NAME_STRING="Sequenze" JUCE_APPLICATION_VERSION_STRING="dev"
        $<$<PLATFORM_ID:Darwin>:JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1>)
    target_link_libraries(${name} PRIVATE pbc_core pbc_stretch pbc_fonts pbc_guidekit $<$<BOOL:${PBC_WITH_WHISPER}>:whisper>
        juce::juce_audio_utils juce::juce_audio_devices juce::juce_audio_formats juce::juce_events juce::juce_gui_basics)
endfunction()
# "Sequenze Codici": makes the codes. Only for the one who gives them.
if(PBC_BUILD_APP AND PBC_FREE_PITCH)
    juce_add_gui_app(SequenzeCodici PRODUCT_NAME "Sequenze Codici" COMPANY_NAME "Matteo" BUNDLE_ID "com.c18promax.sequenze.codici"
        VERSION "${PBC_VERSION}" ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/app/icon/icon.png")
    target_sources(SequenzeCodici PRIVATE codici/Main.cpp codici/Office.cpp app/Access.cpp third_party/monocypher/monocypher.c)
    target_include_directories(SequenzeCodici PRIVATE app codici third_party/monocypher)
    target_compile_definitions(SequenzeCodici PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_APPLICATION_VERSION_STRING="${PBC_VERSION}")
    target_link_libraries(SequenzeCodici PRIVATE juce::juce_gui_basics juce::juce_recommended_config_flags)
endif()

if(PBC_BUILD_APP AND PBC_FREE_PITCH AND PBC_BUILD_ENGINE_TEST)
    juce_add_console_app(pbc_cloud_test PRODUCT_NAME "pbc_cloud_test")
    target_sources(pbc_cloud_test PRIVATE tests/cloud_test.cpp codici/Office.cpp app/Access.cpp app/Cloud.cpp third_party/monocypher/monocypher.c)
    target_include_directories(pbc_cloud_test PRIVATE app codici third_party/monocypher)
    target_compile_definitions(pbc_cloud_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(pbc_cloud_test PRIVATE juce::juce_core)
endif()
if(PBC_BUILD_APP AND PBC_BUILD_ENGINE_TEST)
    pbc_dev_target(pbc_engine_test tests/engine_test.cpp)
endif()
if(PBC_BUILD_APP AND PBC_BUILD_BENCH)
    pbc_dev_target(pbc_pitch_tool tests/pitch_tool.cpp)
    pbc_dev_target(pbc_ui_bench tests/ui_bench.cpp app/SettingsView.cpp app/MenuBar.cpp app/Controls.cpp app/MapMode.cpp) # includes MainComponent.cpp
endif()
if(PBC_BUILD_APP AND PBC_BUILD_BENCH AND PBC_WITH_WHISPER)
    juce_add_console_app(pbc_guide_test PRODUCT_NAME "pbc_guide_test") # the parts found in a guide track
    target_sources(pbc_guide_test PRIVATE tests/guide_test.cpp app/GuideAnalyzer.cpp app/Disk.cpp app/Library.cpp)
    target_include_directories(pbc_guide_test PRIVATE app)
    target_compile_definitions(pbc_guide_test PRIVATE PBC_HAS_WHISPER=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_APPLICATION_NAME_STRING="Sequenze" JUCE_APPLICATION_VERSION_STRING="dev")
    target_link_libraries(pbc_guide_test PRIVATE pbc_core whisper juce::juce_audio_formats juce::juce_events)
    add_executable(pbc_voice_test tests/voice_test.cpp app/VoiceRecognizer.cpp) # accuracy on recorded phrases
    target_include_directories(pbc_voice_test PRIVATE app)
    target_compile_definitions(pbc_voice_test PRIVATE PBC_HAS_WHISPER=1)
    target_link_libraries(pbc_voice_test PRIVATE pbc_core whisper)
    add_executable(pbc_listen_test tests/listen_test.cpp app/VoiceRecognizer.cpp)
    target_include_directories(pbc_listen_test PRIVATE app)
    target_compile_definitions(pbc_listen_test PRIVATE PBC_HAS_WHISPER=1)
    target_link_libraries(pbc_listen_test PRIVATE pbc_core whisper)
endif()

# "Sequenze Ascolto": the open microphone with a name and free sentences. For now it only writes what it would do.
option(PBC_BUILD_LISTEN "Build Sequenze Ascolto" OFF)
option(PBC_APPLE_SPEECH "Sequenze Ascolto: also the Mac's own speech recognition" ON)
if(PBC_BUILD_APP AND PBC_BUILD_LISTEN AND PBC_WITH_WHISPER)
    set(PBC_LISTEN_SOURCES app/ascolto/Ascolto.cpp app/VoiceRecognizer.cpp app/Ui.cpp
        app/AppIcon.cpp app/Library.cpp app/GuideAnalyzer.cpp app/Disk.cpp)
    if(APPLE AND PBC_APPLE_SPEECH)
        enable_language(OBJCXX)
        list(APPEND PBC_LISTEN_SOURCES app/ascolto/AppleSpeech.mm)
        set_source_files_properties(app/ascolto/AppleSpeech.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    else()
        list(APPEND PBC_LISTEN_SOURCES app/ascolto/AppleSpeechNone.cpp)
    endif()
    juce_add_gui_app(SequenzeAscolto
        PRODUCT_NAME "Sequenze Ascolto"
        COMPANY_NAME "Matteo"
        BUNDLE_ID "com.c18promax.sequenze.ascolto"
        VERSION "${PBC_VERSION}"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/app/icon/icon.png"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "Sequenze Ascolto riconosce i comandi a voce. L'audio resta su questo Mac."
        PLIST_TO_MERGE "<plist><dict><key>NSSpeechRecognitionUsageDescription</key><string>Sequenze Ascolto riconosce i comandi a voce. L'audio resta su questo Mac.</string><key>NSAppSleepDisabled</key><true/><key>LSAppNapIsDisabled</key><true/></dict></plist>")
    juce_add_console_app(pbc_ascolto_test PRODUCT_NAME "pbc_ascolto_test")
    target_sources(SequenzeAscolto PRIVATE app/ascolto/Main.cpp ${PBC_LISTEN_SOURCES})
    target_sources(pbc_ascolto_test PRIVATE tests/ascolto_test.cpp ${PBC_LISTEN_SOURCES})
    set_target_properties(pbc_ascolto_test PROPERTIES EXCLUDE_FROM_ALL ON)
    foreach(t SequenzeAscolto pbc_ascolto_test)
        target_include_directories(${t} PRIVATE app)
        target_compile_definitions(${t} PRIVATE PBC_HAS_WHISPER=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1
            JUCE_APPLICATION_NAME_STRING="Sequenze Ascolto" JUCE_APPLICATION_VERSION_STRING="${PBC_VERSION}")
        target_link_libraries(${t} PRIVATE pbc_core pbc_fonts whisper
            juce::juce_audio_utils juce::juce_audio_devices juce::juce_audio_formats juce::juce_events juce::juce_gui_basics
            juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
        if(APPLE AND PBC_APPLE_SPEECH)
            target_link_libraries(${t} PRIVATE "-framework Speech" "-framework AVFoundation")
        endif()
    endforeach()
endif()
