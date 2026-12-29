cmake_minimum_required(VERSION 3.24)
project(TieHuxerPluginKitBridge LANGUAGES CXX)

# Legacy native bridge plugin (PluginKit migration phase 2). Built
# against the SDK published by the host build, in the same
# configuration, so its cpp_abi identity matches the host runtime;
# tools/build-apk.sh stages the packaged plugin.so into the APK as
# lib/arm64-v8a/libtiehuxer_pluginkit_bridge.so. Installing a legacy
# native package copies that file in as the package entry plugin.so
# next to the renamed legacy.so (see README.md in this directory).
# The plugin.json.in here only satisfies hpk_add_plugin packaging;
# converted packages carry a synthesized manifest instead.

set(HUXERUI_HOME "$ENV{HUXERUI_HOME}" CACHE PATH "HuxerUI SDK directory")
if (ANDROID)
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS static PATHS "${HUXERUI_HOME}"
        NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
else()
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS shared HINTS "${HUXERUI_HOME}")
endif()

set(TIEHUXER_SDK "" CACHE PATH "Published TieHuxer PluginKit SDK directory")
if (NOT EXISTS "${TIEHUXER_SDK}/PluginKit.cmake" OR
    NOT EXISTS "${TIEHUXER_SDK}/tiehuxer_contract.bindings.h")
    message(FATAL_ERROR "Set TIEHUXER_SDK to the SDK published by the host build")
endif ()
include("${TIEHUXER_SDK}/PluginKit.cmake")

add_library(tiehuxer-pluginkit-bridge SHARED bridge.cpp)
target_compile_options(tiehuxer-pluginkit-bridge PRIVATE -Wall -Wextra)
target_link_libraries(tiehuxer-pluginkit-bridge PRIVATE dl)
hpk_add_plugin(tiehuxer-pluginkit-bridge MANIFEST plugin.json.in)
