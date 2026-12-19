# ---------------------------------------------------------------------------
# Make this file buildable standalone or as a subdirectory of the root project.
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.15)
project(edge-lighting C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Platform / GL profile auto-detection
# ---------------------------------------------------------------------------
# macOS  → desktop OpenGL Core 3.3 (GLAD loader)
# Windows → OpenGL ES 3.0 (GLAD-GLES2 loader, typically against ANGLE)
# Linux  → OpenGL ES 3.0 (native <GLES3/gl3.h>, link-time symbols)
#
# Each platform contributes:
#  - one compile-def consumed by gl-header.h and main.cpp
#  - the GLSL version line handed to the shader preprocessor (see below)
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

add_compile_definitions(${PLATFORM_DEFINE})
message(STATUS "EdgeLightingEffect: ${PLATFORM_DEFINE} (${GLSL_VERSION})")

# ---------------------------------------------------------------------------
# Shaders are embedded at BUILD time (E3)
# ---------------------------------------------------------------------------
# shaders/generate-shaders.cmake (plain CMake, run with `cmake -P`) resolves the
# `#include` lines of every program in shaders/shader-list.cmake and writes
# generated/shaders.h. Editing a shader, a .glsl chunk or a tuning header only
# re-runs that command: nothing here is a configure dependency. Under Ninja the
# script also writes a depfile naming every file it read, so a new #include
# needs no edit in this file; other generators fall back to the files that
# exist now (a new chunk needs a re-configure there).
# The depfile is written with absolute paths, so the NEW behaviour is the one
# that needs no rewriting (CMP0116 exists from CMake 3.20).
if(POLICY CMP0116)
    cmake_policy(SET CMP0116 NEW)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/shaders/shader-list.cmake")

set(SHADER_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(SHADER_HEADER "${SHADER_GEN_DIR}/shaders.h")
set(SHADER_GENERATOR "${CMAKE_CURRENT_SOURCE_DIR}/shaders/generate-shaders.cmake")
set(SHADER_LIST_FILE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shader-list.cmake")

set(SHADER_GEN_ARGS
    -DGLSL_VERSION=${GLSL_VERSION}
    -DSHADER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shaders
    -DINCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/include
    -DSHADER_LIST=${SHADER_LIST_FILE}
    -DOUTPUT=${SHADER_HEADER}
)
set(SHADER_GEN_DEPENDS "${SHADER_GENERATOR}" "${SHADER_LIST_FILE}")
set(SHADER_GEN_DEPFILE "")
if(CMAKE_GENERATOR MATCHES "Ninja")
    set(SHADER_GEN_DEPFILE DEPFILE "${SHADER_HEADER}.d")
    list(APPEND SHADER_GEN_ARGS -DDEPFILE=${SHADER_HEADER}.d)
else()
    file(GLOB _shader_inputs
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/*-tuning.h")
    list(APPEND SHADER_GEN_DEPENDS ${_shader_inputs})
endif()

add_custom_command(
    OUTPUT "${SHADER_HEADER}"
    COMMAND ${CMAKE_COMMAND} ${SHADER_GEN_ARGS} -P "${SHADER_GENERATOR}"
    DEPENDS ${SHADER_GEN_DEPENDS}
    ${SHADER_GEN_DEPFILE}
    COMMENT "Generating shaders.h"
    VERBATIM
)
add_custom_target(edge-lighting-shaders DEPENDS "${SHADER_HEADER}")

add_library(edge-lighting STATIC
    src/animation/animation-manager.cpp
    src/animation/animation-recipes.cpp
    src/animation/channel-compose.cpp
    src/animation/easing-function.cpp
    src/animation/field-bound-animation.cpp
    src/core/config-equality.cpp
    src/core/config-fields.cpp
    src/core/capacities-check.cpp
    src/core/edge-lighting.cpp
    src/core/shared-buffer-registry.cpp
    src/core/scaled-target.cpp
    src/core/shared-buffer.cpp
    src/renderer/base-renderer.cpp
    src/renderer/renderer-registry.cpp
    src/renderer/builtin-renderers.cpp
    src/renderer/neon-renderer.cpp
    src/renderer/neon-instance.cpp
    src/renderer/neon-programs.cpp
    src/renderer/debug-renderer.cpp
    src/renderer/droplets-renderer.cpp
    src/renderer/lens-flare-renderer.cpp
    src/renderer/spotlight-renderer.cpp
    src/util/capture-util.cpp
    src/util/log-util.cpp
    src/util/stb-image.cpp
)

target_include_directories(edge-lighting PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${SHADER_GEN_DIR}>
    $<INSTALL_INTERFACE:include>
)
target_include_directories(edge-lighting PRIVATE
    ${EXTERNAL_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_dependencies(edge-lighting edge-lighting-shaders)
target_link_libraries(edge-lighting PUBLIC glad)

# ---------------------------------------------------------------------------
# C ABI shared library for FFI / C# interop.
# ---------------------------------------------------------------------------
# Wraps the static edge-lighting lib in a flat extern "C" surface and links it
# whole into a shared object (libedge-lighting-c.{dylib,so} / edge-lighting-c.dll)
# that .NET P/Invoke (or any FFI) can load. Only the el_* symbols are exported;
# everything else is hidden so the C++ ABI never leaks.
add_library(edge-lighting-c SHARED
    capi/el-effect.cpp
    capi/el-field.cpp
    capi/el-animation.cpp
    capi/el-modulator.cpp
)

target_include_directories(edge-lighting-c PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/capi>
    $<INSTALL_INTERFACE:include>
)

target_link_libraries(edge-lighting-c PRIVATE edge-lighting)

set_target_properties(edge-lighting-c PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    OUTPUT_NAME edge-lighting-c
)
