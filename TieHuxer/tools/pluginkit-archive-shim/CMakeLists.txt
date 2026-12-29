cmake_minimum_required(VERSION 3.20)

# CMake initializes Apple deployment defaults during the first project() call.
# Explicit settings and toolchains retain ownership of their target platform.
if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(archive VERSION 0.1.0 LANGUAGES NONE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/HuxerUIProject.cmake")
if (HUXERUI_PROJECT_PLAN_ONLY)
    return()
endif ()

# ZIP-only Archive reader (Stored/Deflate via zlib). This is TieHuxer's own
# implementation of the <huxerui/archive.h> surface Lib-PluginKit uses; it
# replaces Lib-Archive, whose code has no LICENSE. See README.md.
huxerui_add_library(huxerui_archive
        SOURCES
            src/archive_zip.cpp
)

add_library(HuxerUI::Archive ALIAS huxerui_archive)

if (HUXERUI_LIBRARY_GRAPH_ONLY)
    return()
endif ()

target_include_directories(huxerui_archive PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:include>"
)

target_compile_features(huxerui_archive PUBLIC cxx_std_20)

if (WIN32)
    find_package(ZLIB REQUIRED)
    target_link_libraries(huxerui_archive PRIVATE ZLIB::ZLIB)
else ()
    # Android's sysroot and the desktop platforms ship libz; link it directly
    # so the NDK build needs no extra package discovery.
    target_link_libraries(huxerui_archive PRIVATE z)
endif ()

option(HUXERUI_ARCHIVE_BUILD_TESTS "Build the ZIP-only Archive shim tests" OFF)
if (HUXERUI_ARCHIVE_BUILD_TESTS AND NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    enable_testing()
    add_subdirectory(tests)
endif ()
