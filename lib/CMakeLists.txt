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
    -DINCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/internal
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
        "${CMAKE_CURRENT_SOURCE_DIR}/internal/renderer/*-tuning.h")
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
    src/core/config-sanitize.cpp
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

# glm: the public headers use it, so a host needs it on its include path. The
# only copy in the tree lives beside glad and GLFW's headers (external/include),
# and a host of the PUBLIC headers must not get those: a symlinked directory
# holding glm alone is what the target hands out, a COPY of glm where the
# platform cannot link. Never external/include itself: that would hand every
# host glad's and GLFW's headers and undo the GL-free public set, and the
# header gates, which use this same directory, could not tell.
set(EDGE_LIGHTING_GLM_DIR "${CMAKE_BINARY_DIR}/glm-only")
file(MAKE_DIRECTORY "${EDGE_LIGHTING_GLM_DIR}")
if(NOT EXISTS "${EDGE_LIGHTING_GLM_DIR}/glm/glm.hpp")
    # A dangling link (source tree moved, build dir copied) reads as missing:
    # remove it before linking again.
    file(REMOVE_RECURSE "${EDGE_LIGHTING_GLM_DIR}/glm")
    file(CREATE_LINK "${EXTERNAL_DIR}/include/glm" "${EDGE_LIGHTING_GLM_DIR}/glm"
         RESULT _glm_link_result SYMBOLIC)
    if(NOT _glm_link_result EQUAL 0)
        file(COPY "${EXTERNAL_DIR}/include/glm" DESTINATION "${EDGE_LIGHTING_GLM_DIR}")
    endif()
endif()
if(NOT EXISTS "${EDGE_LIGHTING_GLM_DIR}/glm/glm.hpp")
    message(FATAL_ERROR "EdgeLightingEffect: could not stage glm in ${EDGE_LIGHTING_GLM_DIR}")
endif()
# The gates under tests/ compile with exactly this directory and lib/include.
set(EDGE_LIGHTING_GLM_DIR "${EDGE_LIGHTING_GLM_DIR}" PARENT_SCOPE)

# The three header roots (E2):
#   include/         PUBLIC. Core headers a host includes. They include no GL
#                    header: a host with its own GL headers (or glad) can include
#                    all of them in any order.
#   gl-kit/include/  The GL kit: the GL wrappers (ShaderProgram, Framebuffer,
#                    ...), gl-header.h and the capture helpers. Opt-in, through
#                    edge-lighting-gl-kit.
#   internal/        Concrete renderers, LUTs, shared buffers, tuning headers.
#                    Not for hosts; tools and tests reach it through
#                    edge-lighting-internal.
# The library ships NO glad. It compiles against glad's header (a private
# include) and calls its glad_gl* pointers, which resolve to the HOST's glad
# copy: the host links glad and calls gladLoadGLLoader itself.
target_include_directories(edge-lighting
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${EDGE_LIGHTING_GLM_DIR}>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/internal
        ${CMAKE_CURRENT_SOURCE_DIR}/gl-kit/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${SHADER_GEN_DIR}
        ${EXTERNAL_INC_DIR}
)

add_dependencies(edge-lighting edge-lighting-shaders)

# The GL kit: headers only (their .cpp files are in edge-lighting). A host links
# it TOGETHER WITH ITS OWN glad, which these headers need for <glad/glad.h> and
# the glad_gl* pointers. The kit names no glad of its own - the host owns it -
# so every consumer links its glad beside the kit (in this tree: `glad`).
add_library(edge-lighting-gl-kit INTERFACE)
add_library(edge-lighting::gl-kit ALIAS edge-lighting-gl-kit)
target_include_directories(edge-lighting-gl-kit INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/gl-kit/include>
)
target_link_libraries(edge-lighting-gl-kit INTERFACE edge-lighting)

# Everything a tool or a test needs to reach the library's internals: the
# concrete renderers, the generated shaders.h and lib/src. NOT FOR HOSTS.
add_library(edge-lighting-internal INTERFACE)
target_include_directories(edge-lighting-internal INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<BUILD_INTERFACE:${SHADER_GEN_DIR}>
)
target_link_libraries(edge-lighting-internal INTERFACE edge-lighting-gl-kit glad) # in-tree only: tools and tests are hosts that own this glad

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

# The C ABI's sources read the library's internals; only include paths are
# taken (edge-lighting-internal would also link the kit and with it glad).
target_include_directories(edge-lighting-c PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/internal
    ${CMAKE_CURRENT_SOURCE_DIR}/gl-kit/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${EXTERNAL_INC_DIR}
)
target_link_libraries(edge-lighting-c PRIVATE edge-lighting)

# Export ONLY the C ABI (it was 4508 symbols: glad, GLVersion and ~330 C++
# internals), and leave glad undefined - the library ships none, the HOST
# supplies it and calls gladLoadGLLoader. The dylib's glad_gl* references are
# data symbols bound when it loads, against the host's copy:
#   - Apple: `-undefined dynamic_lookup` makes them flat-namespace lookups
#     through the process (the host executable exports its glad symbols as an
#     ordinary executable does). A per-symbol `-U` list would be stricter but
#     would need ~700 names kept in step with glad; instead the exports-dylib
#     gate (tests/CMakeLists.txt) requires every undefined symbol of the dylib
#     to be glad's or come from a system library, so a stray unresolved
#     reference still fails the build of the tests.
#   - ELF: undefined symbols in a shared library are allowed by default and
#     resolve against the executable, which must export them (link it with
#     -rdynamic / --export-dynamic if the glad symbols are not otherwise exported).
if(APPLE)
    target_link_options(edge-lighting-c PRIVATE
        "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/capi/exports-apple.txt"
        "LINKER:-undefined,dynamic_lookup")
    set_target_properties(edge-lighting-c PROPERTIES
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/capi/exports-apple.txt")
elseif(UNIX)
    target_link_options(edge-lighting-c PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/capi/exports-elf.map")
    set_target_properties(edge-lighting-c PROPERTIES
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/capi/exports-elf.map")
endif()

set_target_properties(edge-lighting-c PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    OUTPUT_NAME edge-lighting-c
)
