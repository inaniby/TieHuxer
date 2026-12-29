cmake_minimum_required(VERSION 3.20)

if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(tiehuxer VERSION 0.1.0 LANGUAGES NONE)

include("${CMAKE_CURRENT_SOURCE_DIR}/HuxerUIProject.cmake")
if (HUXERUI_PROJECT_PLAN_ONLY)
    return()
endif ()

file(GLOB_RECURSE APP_SOURCE_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
)
# THP-P0 plugin core + plugin page: listed explicitly (and removed from
# the glob above) so the plugin line's file ownership is visible here.
# Pure C++ core (src/core/plugin_*), host-tested by tests/plugin_tests.cpp;
# P3: script sandbox execution layer (plugin_script) + builtin
# manager package (plugin_builtin); no new linked library.
list(FILTER APP_SOURCE_FILES EXCLUDE REGEX "src/(core/plugin_|plugin_page|pluginkit/)")
list(APPEND APP_SOURCE_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_json.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_sha256.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_manifest.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_core.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_extension.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_builtin.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_script.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_exec.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_native_contract.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_kit_legacy.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_package_kind.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_kit_bridge.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_build_task.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/plugin_project.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin_page.cpp"
)

if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    if (WIN32)
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/main.cpp")
    elseif (APPLE AND NOT IOS)
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/main.cpp")
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/main.cpp")
    endif ()
endif ()

huxerui_add_app(tiehuxer
        SOURCES
            ${APP_SOURCE_FILES}
        RESOURCES
            resources
        RESOURCE_NAMESPACE
            app
        ${HUXERUI_APP_RESOURCE_OUTPUT_ARGUMENTS}
        BUNDLE_NAME
            "TieHuxer"
        BUNDLE_IDENTIFIER
            "com.inanib.aster"
)

huxerui_configure_project_app(tiehuxer)

# Official HuxerUI Lib-CodeEditor (user decision 2026-12-16, DECISIONS D-7).
# Local checkout only; the manual pipeline must not download at build time.
set(TIEHUXER_CODEEDITOR_DIR "$ENV{HOME}/workspace/projects/Lib-CodeEditor"
        CACHE PATH "Local Lib-CodeEditor checkout")
huxerui_use_library(tiehuxer
        TARGET HuxerUI::CodeEditor
        PATH "${TIEHUXER_CODEEDITOR_DIR}"
)

# Official Lib-Lottie (P1 probe passed on SDK 0.7.1 + arm64:
# Lottie/ThorVG +530KB stripped .so). Lib-Icons dropped in the P1
# polish round: original icons are used directly (D-3 grant).
# Local checkouts only.
# ThorVG is pre-seeded so configure never downloads (pinned copy in
# ~/workspace/toolchains/thorvg-src from the probe).
set(FETCHCONTENT_SOURCE_DIR_LOTTIE_TVG "$ENV{HOME}/workspace/toolchains/thorvg-src"
        CACHE PATH "Pre-seeded ThorVG source for Lib-Lottie")
set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL "" FORCE)
huxerui_use_library(tiehuxer
        TARGET HuxerUI::Lottie
        PATH "$ENV{HOME}/workspace/projects/Lib-Lottie"
)

# Official Lib-Terminal (P2 terminal line). Android shell sessions are
# Unsupported in the library; src/terminal/ provides a self-written PTY
# backend through its public TerminalBackend interface, library used
# read-only. libvterm/utf8proc are pre-seeded (pinned tarballs, SHA256
# verified against the library CMake) so configure never downloads.
set(FETCHCONTENT_SOURCE_DIR_TERMINAL_VTERM
        "$ENV{HOME}/workspace/toolchains/libvterm-src"
        CACHE PATH "Pre-seeded libvterm source for Lib-Terminal")
set(FETCHCONTENT_SOURCE_DIR_TERMINAL_UTF8PROC
        "$ENV{HOME}/workspace/toolchains/utf8proc-src"
        CACHE PATH "Pre-seeded utf8proc source for Lib-Terminal")
huxerui_use_library(tiehuxer
        TARGET HuxerUI::Terminal
        PATH "$ENV{HOME}/workspace/projects/Lib-Terminal"
)

# Official Lib-WebView (UI-022/UI-042, 2026-12-18): embedded
# browser for the 文档 page / 官方网站. Android adapter is a Java
# PlatformView (org.huxerui.lib.webview.HuxerUIWebView); the manual
# pipeline dexes that one class in tools/build-apk.sh.
# Local checkout only.
huxerui_use_library(tiehuxer
        TARGET HuxerUI::WebView
        PATH "$ENV{HOME}/workspace/projects/Lib-WebView"
)

# Official Lib-ColorPicker (P4c designer color editor, P4-10):
# probe passed 2026-12-21 -- all four sources compile against SDK
# 0.8.0 headers for arm64/android-26 (mcpp.toml still pins 0.7.0;
# CMake scaffold is the same shape as the other libs).  No
# dependencies, no Java/dex side.  Local checkout only.
huxerui_use_library(tiehuxer
        TARGET HuxerUI::ColorPicker
        PATH "$ENV{HOME}/workspace/projects/Lib-ColorPicker"
)

# Official Lib-Git (P4-G1 local, P4-1): local checkout pinned at
# fafac0d (MIT, no tag).  libgit2 v1.9.7 + mbedTLS 3.6.7 are
# pre-seeded under ~/workspace/toolchains (tarball SHA256 verified
# against the library CMake pins 1a4fbe75…/a7e8bcbe…) so the
# FETCHCONTENT_FULLY_DISCONNECTED pipeline never downloads; a
# missing pre-seed fails configure instead of fetching.  SSH stays
# off (library default), HTTPS uses the bundled mbedTLS.  License
# files are staged into assets/licenses by tools/build-apk.sh.
set(FETCHCONTENT_SOURCE_DIR_LIBGIT2
        "$ENV{HOME}/workspace/toolchains/libgit2-src"
        CACHE PATH "Pre-seeded libgit2 v1.9.7 source for Lib-Git")
set(FETCHCONTENT_SOURCE_DIR_MBEDTLS
        "$ENV{HOME}/workspace/toolchains/mbedtls-src"
        CACHE PATH "Pre-seeded mbedTLS 3.6.7 source for Lib-Git")
huxerui_use_library(tiehuxer
        TARGET HuxerUI::Git
        PATH "$ENV{HOME}/workspace/projects/Lib-Git"
)

# Official Lib-SecureStorage (P4-G2 token vault, P4-3): local
# checkout pinned at 2143fac (MIT).  Git HTTPS tokens are stored
# with UserVerification::None (no biometric prompt; the host
# Activity is not a FragmentActivity, so verification tiers
# cannot run).  Android side is one Java module
# (SecureStorageModule.java) dexed by tools/build-apk.sh together
# with its androidx.biometric dependency closure pre-seeded under
# ~/workspace/toolchains/androidx (Google Maven AARs, versions
# from biometric 1.1.0's POM).  Local checkout only.
huxerui_use_library(tiehuxer
        TARGET HuxerUI::SecureStorage
        PATH "$ENV{HOME}/workspace/projects/Lib-SecureStorage"
)

# Official Lib-PluginKit (migration phase 1, user decision
# 2026-12-24): native-tier backbone. Lib-Archive has no LICENSE and
# must not be linked, so HPK_ARCHIVE_SOURCE_DIR points at our own
# ZIP-only shim (tools/pluginkit-archive-shim, same ArchiveReader
# surface PluginKit uses, self-written on zlib). nlohmann_json is
# pre-seeded so configure never downloads.
set(HPK_ARCHIVE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/pluginkit-archive-shim"
        CACHE PATH "Self-written ZIP-only Archive shim for PluginKit" FORCE)
set(FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON
        "$ENV{HOME}/workspace/toolchains/nlohmann-json-src"
        CACHE PATH "Pre-seeded nlohmann_json 3.12 for Lib-PluginKit")
huxerui_use_library(tiehuxer
        TARGET HuxerUI::PluginKit
        PATH "$ENV{HOME}/workspace/projects/Lib-PluginKit"
)
if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    hpk_add_sdk(tiehuxer
            HEADERS src/pluginkit/sdk
            OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk")
    hpk_use_worker(tiehuxer)
    if (ANDROID)
        # Restore the host export surface the SDK static target used
        # to impose via INTERFACE_LINK_OPTIONS
        # (_huxerui_configure_android_static_target:
        # --undefined-glob=Java_*/JNI_OnLoad/JNI_OnUnload plus the
        # HuxerUIAndroid.exports version script). hpk_use_worker's
        # Android rebind replaces every HuxerUI::huxerui link with
        # hpk_runtime (PluginKitAndroid.cmake
        # _hpk_android_rebind_all), so those interface options no
        # longer reach this target and the host exported all of its
        # symbols (11,067 in noribbon, .dynstr alone 1,091,575 B;
        # research/PLUGIN-KIT-PHASE4-METRICS-20261225.md section 3).
        # Nothing links the host library: plugins and the legacy
        # bridge link libhpk_runtime + libc++_shared only, and the
        # framework Java_* natives now live in libhpk_runtime /
        # libhpk_android. Re-apply the same restriction here with a
        # host-owned copy of the script so an SDK layout change
        # cannot silently drop it again; tools/build-apk.sh guards
        # the exported-symbol count of the packaged library.
        set(TIEHUXER_ANDROID_EXPORTS
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tiehuxer-android.exports")
        target_link_options(tiehuxer PRIVATE
                "LINKER:--undefined-glob=Java_*"
                "LINKER:--undefined-glob=JNI_OnLoad"
                "LINKER:--undefined-glob=JNI_OnUnload"
                "LINKER:--version-script=${TIEHUXER_ANDROID_EXPORTS}")
        set_property(TARGET tiehuxer APPEND PROPERTY
                LINK_DEPENDS "${TIEHUXER_ANDROID_EXPORTS}")
    endif ()
    # Legacy-package conversion synthesizes plugin.json at runtime
    # and must stamp the host cpp_abi identity (the same string
    # hpk_add_plugin stamps into converted packages' bridge and
    # sdk/cpp-abi.txt). PluginKit only defines HPK_SDK_ABI for its
    # own and plugin targets, so mirror _hpk_set_abi here for the
    # one host TU that reports it (pluginkit_host::HostCppAbi).
    if (ANDROID)
        get_property(TIEHUXER_HPK_RUNTIME_ID GLOBAL
                PROPERTY HPK_ANDROID_RUNTIME_ID)
        if (NOT TIEHUXER_HPK_RUNTIME_ID)
            message(FATAL_ERROR
                    "HPK_ANDROID_RUNTIME_ID unset; PluginKit Android "
                    "runtime identity unavailable for legacy conversion")
        endif ()
        set_source_files_properties(src/pluginkit_host.cpp PROPERTIES
                COMPILE_DEFINITIONS
                "HPK_SDK_ABI=\"android-${TIEHUXER_HPK_RUNTIME_ID}-$<IF:$<CONFIG:Debug>,debug,release>\"")
    endif ()
endif ()

if (HUXERUI_LIBRARY_GRAPH_ONLY)
    return()
endif ()

# SweetLine 2.0.0 (MIT) provides .t syntax highlighting, same engine as
# the original 结绳 host. FetchContent with a local SOURCE_DIR keeps the
# build offline and pins the exact local checkout (tag 2.0.0 clone under
# research/; the old 1.3.2 clone at ~/workspace/projects/SweetLine is
# untouched). Plain set, not CACHE: a stale build dir must not silently
# keep pointing at the 1.3.2 checkout.
set(SWEETLINE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SWEETLINE_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(SWEETLINE_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(SWEETLINE_BUILD_ANDROID_JNI OFF CACHE BOOL "" FORCE)
set(SWEETLINE_BUILD_WASM_EMBIND OFF CACHE BOOL "" FORCE)
set(SWEETLINE_BUILD_APPLE_FRAMEWORK OFF CACHE BOOL "" FORCE)
if (NOT DEFINED TIEHUXER_SWEETLINE_DIR)
    set(TIEHUXER_SWEETLINE_DIR
            "$ENV{HOME}/workspace/tiecode-huxerui/research/sweetline-2.0.0-eval/SweetLine-2.0.0")
endif ()
include(FetchContent)
FetchContent_Declare(sweetline SOURCE_DIR "${TIEHUXER_SWEETLINE_DIR}")
FetchContent_MakeAvailable(sweetline)
target_link_libraries(tiehuxer PRIVATE SweetLine::sweetline_static)
# zlib inflate for the self-written minimal ZIP importer (Lib-Archive
# has no LICENSE and must not be linked).
target_link_libraries(tiehuxer PRIVATE z)

# PERF-A: the drawn-component canvas hot files compile -O2 even
# in Debug builds (the shipped debug package is CMAKE_BUILD_TYPE
# =Debug => -O0, which dominated canvas frame time; probe/ribbon
# semantics are preprocessor-driven and unaffected).  Release
# builds already optimise; the flag is then a no-op duplicate.
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
            src/designer/drawn_editor.cpp
            src/designer/designer_page.cpp
            PROPERTIES COMPILE_OPTIONS "-O2")
endif ()
