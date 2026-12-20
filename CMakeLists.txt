cmake_minimum_required(VERSION 3.15)
project(EdgeLightingEffect C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Default build type
# ---------------------------------------------------------------------------
# Without this, a bare `cmake -S . -B build` - the command in README.md and
# CLAUDE.md, and so the one everybody actually runs - leaves CMAKE_BUILD_TYPE
# empty, and an empty build type contributes NO optimisation flag at all. The
# compile line for the library was literally:
#
#     clang++ -DPLATFORM_MACOS -I... -g -std=gnu++17 -arch arm64 -fPIC -c ...
#
# so every host linking libedge-lighting.a got an unoptimised build of the LUT
# bakes, the colour conversions, the contour tracer and the whole C ABI.
# Measured against -O3: the per-frame config path ran 1.5x slower and the
# static library was 11.6 MB instead of 844 KB.
#
# Only a default. An explicit -DCMAKE_BUILD_TYPE=Debug (or a multi-config
# generator, which drives the choice per-build and leaves this variable empty
# by design) is left exactly as it was found.
get_property(_isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _isMultiConfig AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type (Debug, Release, RelWithDebInfo, MinSizeRel)" FORCE)
    message(STATUS "EdgeLightingEffect: no CMAKE_BUILD_TYPE set - defaulting to Release")
endif()
set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)

# Build everything position-independent so the static lib + glad can be linked
# into the edge-lighting-c shared library (required on Linux; harmless on macOS).
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ---------------------------------------------------------------------------
# Platform / GL profile auto-detection
# ---------------------------------------------------------------------------
# macOS  → desktop OpenGL Core 3.3 (GLAD loader)
# Windows → OpenGL ES 3.0 (GLAD-GLES2 loader, typically against ANGLE)
# Linux  → OpenGL ES 3.0 (native <GLES3/gl3.h>, link-time symbols)
#
# Each platform contributes:
#  - one compile-def consumed by gl-header.h and main.cpp
#  - the GLSL version line handed to the shader preprocessor (lib/shaders/generate-shaders.cmake)
if(APPLE)
    set(PLATFORM_DEFINE "PLATFORM_MACOS")
    set(GLSL_VERSION "#version 330 core")
elseif(WIN32)
    set(PLATFORM_DEFINE "PLATFORM_WINDOWS")
    set(GLSL_VERSION "#version 300 es")
elseif(UNIX)
    set(PLATFORM_DEFINE "PLATFORM_LINUX")
    set(GLSL_VERSION "#version 300 es")
else()
    message(FATAL_ERROR "Unsupported platform")
endif()

message(STATUS "EdgeLightingEffect: ${PLATFORM_DEFINE} (${GLSL_VERSION})")
add_compile_definitions(${PLATFORM_DEFINE})

# ---------------------------------------------------------------------------
# Compile-time log threshold
# ---------------------------------------------------------------------------
# A LOG_x below it is compiled out: no code, no format string in the binary and
# its arguments are never evaluated. The macros live in a public header, so the
# definition goes to every target (library, C ABI, demos, tools, tests) or they
# would disagree. AUTO is DEBUG in a Debug build and INFO otherwise; ERROR can
# not be switched off (it feeds the last error). A runtime threshold sits on top
# (Util::SetLogLevel).
set(EDGE_LIGHTING_LOG_LEVEL "AUTO" CACHE STRING "Compile-time log threshold: AUTO, DEBUG, INFO, WARN or ERROR")
set_property(CACHE EDGE_LIGHTING_LOG_LEVEL PROPERTY STRINGS AUTO DEBUG INFO WARN ERROR)
if(EDGE_LIGHTING_LOG_LEVEL STREQUAL "AUTO")
    add_compile_definitions("EDGE_LIGHTING_LOG_LEVEL=$<IF:$<CONFIG:Debug>,0,1>")
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "DEBUG")
    add_compile_definitions(EDGE_LIGHTING_LOG_LEVEL=0)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "INFO")
    add_compile_definitions(EDGE_LIGHTING_LOG_LEVEL=1)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "WARN")
    add_compile_definitions(EDGE_LIGHTING_LOG_LEVEL=2)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "ERROR")
    add_compile_definitions(EDGE_LIGHTING_LOG_LEVEL=3)
else()
    message(FATAL_ERROR "EDGE_LIGHTING_LOG_LEVEL must be AUTO, DEBUG, INFO, WARN or ERROR")
endif()

# Paths
set(EXTERNAL_DIR ${CMAKE_SOURCE_DIR}/external)
set(EXTERNAL_INC_DIR ${EXTERNAL_DIR}/include)
set(EXTERNAL_SRC_DIR ${EXTERNAL_DIR}/src)

# ---------------------------------------------------------------------------
# macOS GLFW architecture selection
# ---------------------------------------------------------------------------
# Prebuilt GLFW dylibs live under external/lib/{arm64,x86_64,universal}. Pick
# the slice that matches the target arch so the binary links and runs on both
# Apple Silicon and Intel:
#   - honour an explicit CMAKE_OSX_ARCHITECTURES (a multi-arch value like
#     "arm64;x86_64" selects the universal slice)
#   - otherwise fall back to the host processor (CMAKE_HOST_SYSTEM_PROCESSOR
#     reports arm64 on Apple Silicon, x86_64 on Intel).
if(APPLE)
    if(CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _osx_arch_count)
        if(_osx_arch_count GREATER 1)
            set(GLFW_ARCH "universal")
        else()
            set(GLFW_ARCH "${CMAKE_OSX_ARCHITECTURES}")
        endif()
    else()
        set(GLFW_ARCH "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()

    if(NOT GLFW_ARCH MATCHES "^(arm64|x86_64|universal)$")
        message(FATAL_ERROR "Unsupported macOS arch for GLFW: '${GLFW_ARCH}' "
                            "(expected arm64, x86_64, or a universal build)")
    endif()

    set(EXTERNAL_LIB_DIR ${EXTERNAL_DIR}/lib/${GLFW_ARCH})
    message(STATUS "EdgeLightingEffect: GLFW arch = ${GLFW_ARCH}")
else()
    set(EXTERNAL_LIB_DIR ${EXTERNAL_DIR}/lib/universal)
endif()

# GLAD library
add_library(glad STATIC ${EXTERNAL_SRC_DIR}/glad.c)
target_include_directories(glad PUBLIC ${EXTERNAL_INC_DIR})
target_link_libraries(glad PRIVATE ${CMAKE_DL_LIBS})

# GLFW library
add_library(glfw SHARED IMPORTED)
set_target_properties(glfw PROPERTIES
    IMPORTED_LOCATION "${EXTERNAL_LIB_DIR}/libglfw.3.dylib"
    INTERFACE_INCLUDE_DIRECTORIES "${EXTERNAL_INC_DIR}"
)

add_subdirectory(lib)
# Sources both demos compile: the table-driven field panel and its helpers. They
# include only ImGui and the standard library (see demo-common/src/panel-field.h).
set(DEMO_COMMON_DIR ${CMAKE_SOURCE_DIR}/demo-common/src)
set(DEMO_COMMON_SOURCES
    ${DEMO_COMMON_DIR}/field-panel.cpp
    ${DEMO_COMMON_DIR}/panel-labels.cpp
    ${DEMO_COMMON_DIR}/panel-widgets.cpp
    ${DEMO_COMMON_DIR}/animation-row.cpp
    ${DEMO_COMMON_DIR}/background-panel.cpp
    ${DEMO_COMMON_DIR}/color-picker-panel.cpp
    ${DEMO_COMMON_DIR}/layer-order-panel.cpp
    ${DEMO_COMMON_DIR}/panel-hooks.cpp
    ${DEMO_COMMON_DIR}/spotlight-tools.cpp
)
add_subdirectory(demo)
add_subdirectory(demo-capi)

# Off by default: the harness behind docs/pages/neon-resolution-scale-comparison.html
# and a regression check for the neon's resolution scale, and the generator of
# docs/guides/neon-onboarding-guide.md's figures. Not part of the library or the
# demos. See tools/neon-scale-check/README.md and
# tools/neon-guide-figures/README.md.
option(EDGE_LIGHTING_BUILD_TOOLS "Build tools/neon-scale-check and tools/neon-guide-figures" OFF)
if(EDGE_LIGHTING_BUILD_TOOLS)
    # Before the subdirectory: tools/neon-scale-check registers a CPU-only ctest.
    enable_testing()
    add_subdirectory(tools/neon-scale-check)
    add_subdirectory(tools/neon-guide-figures)
endif()

# Off by default: the CPU unit tests (GoogleTest, vendored in external/googletest,
# see external/googletest/VENDORED.md). They never need a GL context. Run with
# `ctest --test-dir build --output-on-failure`. See tests/README.md.
option(EDGE_LIGHTING_BUILD_TESTS "Build the GoogleTest CPU unit tests under tests/" OFF)
# The Python and clang gates (symbol tables, header closure, isolation, shader
# rules, field completeness, doc links) need Python 3 and a clang. With tests on
# and either missing, configuring FAILS, since a gate that is not registered
# reports nothing and looks like a pass. Turn this on only for a box that cannot
# have them: the same gates are then dropped with a warning.
option(EDGE_LIGHTING_ALLOW_SKIPPED_GATES "With tests on, warn instead of failing when Python 3 or clang is missing" OFF)
if(EDGE_LIGHTING_BUILD_TESTS)
    enable_testing()
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    add_subdirectory(external/googletest ${CMAKE_BINARY_DIR}/external/googletest EXCLUDE_FROM_ALL)
    add_subdirectory(tests)
    add_subdirectory(tools/capi-check)
endif()
