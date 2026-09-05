cmake_minimum_required(VERSION 3.22)

# Read version from VERSION file
file(READ "${CMAKE_SOURCE_DIR}/VERSION" DAWSHARE_VERSION)
string(STRIP "${DAWSHARE_VERSION}" DAWSHARE_VERSION)

project(DawShare VERSION ${DAWSHARE_VERSION} LANGUAGES C CXX)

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
        set(VERSION_STRING "${DAWSHARE_VERSION}-dev.${_timestamp}.${_short_sha}")
    else()
        set(VERSION_STRING "${DAWSHARE_VERSION}")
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
set(DAWSHARE_FORMATS VST3 AU LV2 Standalone)
set(AAX_SDK_PATH "${CMAKE_SOURCE_DIR}/third_party/AAX_SDK")
if((APPLE OR WIN32) AND EXISTS "${AAX_SDK_PATH}/Interfaces/ACF")
    juce_set_aax_sdk_path("${AAX_SDK_PATH}")
    list(APPEND DAWSHARE_FORMATS AAX)
endif()

juce_add_plugin(DawShare
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "Dichotic Studios"
    BUNDLE_ID "com.dichoticstudios.dawshare"
    PLUGIN_MANUFACTURER_CODE Dcht
    PLUGIN_CODE DawS
    FORMATS ${DAWSHARE_FORMATS}
    PRODUCT_NAME "DawShare"
    PLUGIN_DESC "Stream your DAW master bus to a browser link"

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

    LV2URI https://dichoticstudios/plugins/dawshare
)

# CLAP plugin wrapper
clap_juce_extensions_plugin(
    TARGET DawShare
    CLAP_ID "com.dichoticstudios.dawshare"
    CLAP_FEATURES audio-effect utility
)

juce_generate_juce_header(DawShare)

target_sources(DawShare
    PRIVATE
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/net/WhipPublisher.cpp
        src/net/SessionClient.cpp
        src/audio/OpusStreamEncoder.cpp
)

# Binary data for web files
juce_add_binary_data(DawShareData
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

target_compile_definitions(DawShare
    PUBLIC
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
    PRIVATE
        DONT_SET_USING_JUCE_NAMESPACE=1
        DAWSHARE_BUILD_CHANNEL="${BUILD_CHANNEL}"
        DAWSHARE_VERSION_STRING="${VERSION_STRING}"
)

# =============================================================================
# Streaming dependencies: Opus (encode) + libdatachannel (WebRTC/WHIP)
# =============================================================================

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/opus EXCLUDE_FROM_ALL)

# DTLS via Mbed TLS rather than OpenSSL. Built from source so it produces every
# architecture the plugin does: Homebrew's OpenSSL is arm64-only, which silently
# breaks the x86_64 slice of a universal build, and it would put a system
# dependency in front of CI on all three platforms.
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
add_compile_definitions(MBEDTLS_USER_CONFIG_FILE="${CMAKE_SOURCE_DIR}/cmake/mbedtls_user_config.h")
add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)

# libdatachannel looks for a MbedTLS::MbedTLS target before falling back to
# find_package, so satisfying it here keeps it off the system.
# IMPORTED, so libdatachannel's install(EXPORT) does not demand it be part of
# an export set. Nothing here is installed; the plugin links it statically.
if(NOT TARGET MbedTLS::MbedTLS)
    add_library(MbedTLS::MbedTLS INTERFACE IMPORTED GLOBAL)
    target_link_libraries(MbedTLS::MbedTLS INTERFACE mbedtls mbedx509 mbedcrypto)
endif()

set(USE_MBEDTLS ON CACHE BOOL "" FORCE)

# libSRTP runs its own find_package(MbedTLS) and ignores the target above, so
# point it at its built-in crypto instead of a system library it will not find.
set(ENABLE_MBEDTLS OFF CACHE BOOL "" FORCE)
set(ENABLE_OPENSSL OFF CACHE BOOL "" FORCE)
set(ENABLE_NSS OFF CACHE BOOL "" FORCE)

set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_TESTS ON CACHE BOOL "" FORCE)
set(NO_WEBSOCKET ON CACHE BOOL "" FORCE)

# CMake 4 dropped support for cmake_minimum_required below 3.5, which
# libdatachannel's vendored plog still declares. Scoped to this subtree only.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
add_subdirectory(third_party/libdatachannel EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_VERSION_MINIMUM)

target_link_libraries(DawShare
    PRIVATE
        LibDataChannel::LibDataChannelStatic
        Opus::opus
)

target_link_libraries(DawShare
    PRIVATE
        DawShareData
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
