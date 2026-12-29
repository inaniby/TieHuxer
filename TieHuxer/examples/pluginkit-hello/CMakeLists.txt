cmake_minimum_required(VERSION 3.24)
project(TieHuxerPluginKitHello LANGUAGES CXX)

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

add_library(pluginkit-hello SHARED hello.cpp)
hpk_add_plugin(pluginkit-hello MANIFEST plugin.json.in)
