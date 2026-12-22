cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if ("${CMAKE_SYSTEM_NAME}" STREQUAL "iOS" OR IOS)
    set(CMAKE_OSX_ARCHITECTURES "arm64")
else()
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
endif()
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(TurboDash VERSION 1.0.0)

if (ANDROID)
    # EXPERIMENTAL Android build: only the features that use Geode's
    # cross-platform hooks. Everything that patches Windows machine code
    # (visibility, sections, sprite drawing, multi-core, audio preload,
    # song cache, stall sampler) is Windows-only.
    set(SOURCES
        src/main.cpp
        src/android.cpp
        src/labels.cpp
        src/fastload.cpp
        src/latency.cpp
        src/profiler.cpp
        src/profdrill.cpp
        src/profpart.cpp
    )
else()
    file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)
    list(REMOVE_ITEM SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/android.cpp)
endif()

add_library(${PROJECT_NAME} SHARED ${SOURCES})

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Unable to find Geode SDK! Please define GEODE_SDK environment variable to point to Geode")
else()
    message(STATUS "Found Geode: $ENV{GEODE_SDK}")
endif()

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)

if (WIN32)
    # winmm: timeBeginPeriod, avrt: multimedia (MMCSS) thread scheduling
    target_link_libraries(${PROJECT_NAME} winmm avrt psapi)
endif()

setup_geode_mod(${PROJECT_NAME})
