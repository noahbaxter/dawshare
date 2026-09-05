cmake_minimum_required(VERSION 3.22)

# Read version from VERSION file
file(READ "${CMAKE_SOURCE_DIR}/VERSION" AUDIOPLUGIN_VERSION)
string(STRIP "${AUDIOPLUGIN_VERSION}" AUDIOPLUGIN_VERSION)

project(AudioPlugin VERSION ${AUDIOPLUGIN_VERSION} LANGUAGES C CXX)

# Build channel: DEV or RELEASE (passed via -DBUILD_CHANNEL=...)
if(NOT DEFINED BUILD_CHANNEL)
    set(BUILD_CHANNEL "DEV")
endif()

# Full version string including prerelease suffix (passed via -DVERSION_STRING=...)
# For local dev builds, generate a timestamped version automatically
if(NOT DEFINED VERSION_STRING)
    if(BUILD_CHANNEL STREQUAL "DEV")
        string(TIMESTAMP _timestamp "%Y%m%d%H%M%S" UTC)
        execute_process(
            COMMAND git rev-parse --short HEAD
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            OUTPUT_VARIABLE _short_sha
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(_short_sha STREQUAL "")
            set(_short_sha "local")
        endif()
        set(VERSION_STRING "${AUDIOPLUGIN_VERSION}-dev.${_timestamp}.${_short_sha}")
    else()
        set(VERSION_STRING "${AUDIOPLUGIN_VERSION}")
    endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Suppress warnings from JUCE (third-party code we can't control)
set(_saved_cxx_flags "${CMAKE_CXX_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -w")
add_subdirectory(third_party/JUCE)
set(CMAKE_CXX_FLAGS "${_saved_cxx_flags}")

# CLAP support via clap-juce-extensions
add_subdirectory(third_party/clap-juce-extensions EXCLUDE_FROM_ALL)

# On Windows with MSVC, install WebView2 if not present
if(MSVC)
    set(WEBVIEW2_VERSION "1.0.3856.49")
    set(WEBVIEW2_PACKAGE_DIR "${CMAKE_SOURCE_DIR}/packages/Microsoft.Web.WebView2.${WEBVIEW2_VERSION}")

    if(NOT EXISTS "${WEBVIEW2_PACKAGE_DIR}")
        message(STATUS "Installing WebView2 NuGet package...")
        execute_process(
            COMMAND powershell -ExecutionPolicy Bypass -NoProfile -File
                "${CMAKE_SOURCE_DIR}/scripts/DownloadWebView2.ps1"
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            RESULT_VARIABLE WEBVIEW2_RESULT
        )
        if(NOT WEBVIEW2_RESULT EQUAL 0)
            message(FATAL_ERROR "Failed to install WebView2 package. Result: ${WEBVIEW2_RESULT}")
        endif()
    endif()

    # Point JUCE's FindWebView2 to our local package
    set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_SOURCE_DIR}/packages" CACHE PATH "" FORCE)
endif()

# AAX support, only when the (NDA'd, not committed) SDK is present locally
set(AUDIOPLUGIN_FORMATS VST3 AU LV2 Standalone)
set(AAX_SDK_PATH "${CMAKE_SOURCE_DIR}/third_party/AAX_SDK")
if((APPLE OR WIN32) AND EXISTS "${AAX_SDK_PATH}/Interfaces/ACF")
    juce_set_aax_sdk_path("${AAX_SDK_PATH}")
    list(APPEND AUDIOPLUGIN_FORMATS AAX)
endif()

juce_add_plugin(AudioPlugin
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME ""
    BUNDLE_ID "com.example.audioplugin"
    PLUGIN_MANUFACTURER_CODE Manu
    PLUGIN_CODE AuPl
    FORMATS ${AUDIOPLUGIN_FORMATS}
    PRODUCT_NAME "Audio Plugin"
    PLUGIN_DESC "An audio plugin"

    # WebView requirements
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE

    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE

    VST3_CATEGORIES Fx

    # AAX category (change per-plugin: EQ, Dynamics, PitchShift, Reverb, Delay,
    # Modulation, Harmonic, NoiseReduction, Dither, SoundField, Effect, etc.)
    AAX_CATEGORY "AAX_ePlugInCategory_Effect"

    LV2URI https://example.com/plugins/audioplugin
)

# CLAP plugin wrapper
clap_juce_extensions_plugin(
    TARGET AudioPlugin
    CLAP_ID "com.example.audioplugin"
    CLAP_FEATURES audio-effect utility
)

juce_generate_juce_header(AudioPlugin)

target_sources(AudioPlugin
    PRIVATE
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
)

# Binary data for web files
juce_add_binary_data(AudioPluginData
    NAMESPACE BinaryData
    SOURCES
        web/index.html
        web/main.js
        web/main.css
        web/lib/juce-bridge.js
        web/lib/juce/index.js
        web/lib/juce/check_native_interop.js
        web/lib/update-checker.js
)

target_compile_definitions(AudioPlugin
    PUBLIC
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
    PRIVATE
        DONT_SET_USING_JUCE_NAMESPACE=1
        AUDIOPLUGIN_BUILD_CHANNEL="${BUILD_CHANNEL}"
        AUDIOPLUGIN_VERSION_STRING="${VERSION_STRING}"
)

target_link_libraries(AudioPlugin
    PRIVATE
        AudioPluginData
        juce::juce_audio_basics
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_plugin_client
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_core
        juce::juce_data_structures
        juce::juce_dsp
        juce::juce_events
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
