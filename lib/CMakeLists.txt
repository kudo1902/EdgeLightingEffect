# ---------------------------------------------------------------------------
# Builds as a subdirectory of the root project or on its own (cmake -S lib).
# Only the library is built on its own, and no install rules
# exist: the library is consumed in-tree (add_subdirectory).
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.15)
project(edge-lighting C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Platform, GLSL version, log threshold and external/ paths: shared with the root
# (the include guard makes it a no-op when the root already ran it), with a
# default for each so this file configures on its own.
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/edge-lighting-platform.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/edge-lighting-warnings.cmake")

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
        "${CMAKE_CURRENT_SOURCE_DIR}/internal/renderer/*/*-tuning.h")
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
    src/config/config-equality.cpp
    src/config/config-fields.cpp
    src/config/config-sanitize.cpp
    src/config/capacities-check.cpp
    src/core/edge-lighting.cpp
    src/core/edge-lighting-config.cpp
    src/core/edge-lighting-context.cpp
    src/core/edge-lighting-renderers.cpp
    src/buffer/shared-buffer-registry.cpp
    src/buffer/scaled-target.cpp
    src/buffer/shared-buffer.cpp
    src/renderer/base-renderer.cpp
    src/renderer/renderer-registry.cpp
    src/renderer/builtin-renderers.cpp
    src/renderer/neon/neon-renderer.cpp
    src/renderer/neon/neon-renderer-shared.cpp
    src/renderer/neon/neon-renderer-summed.cpp
    src/renderer/neon/neon-instance.cpp
    src/renderer/neon/neon-instance-config.cpp
    src/renderer/neon/neon-instance-prepare.cpp
    src/renderer/neon/neon-instance-render.cpp
    src/renderer/neon/neon-instance-ensure.cpp
    src/renderer/neon/neon-inputs.cpp
    src/renderer/neon/neon-inputs-geometry.cpp
    src/renderer/neon/neon-rect-state.cpp
    src/renderer/neon/neon-rect-keys.cpp
    src/renderer/neon/neon-programs.cpp
    src/renderer/neon/neon-pass-stages.cpp
    src/renderer/neon/neon-pass-batch.cpp
    src/renderer/neon/neon-pass-composite.cpp
    src/renderer/neon/neon-pass-offscreen.cpp
    src/renderer/neon/neon-pass-cover.cpp
    src/renderer/neon/neon-pass-emission.cpp
    src/renderer/neon/neon-pass-uniforms.cpp
    src/renderer/debug/debug-renderer.cpp
    src/renderer/droplets/droplets-renderer.cpp
    src/renderer/lens-flare/lens-flare-renderer.cpp
    src/renderer/spotlight/spotlight-renderer.cpp
    src/gl/capture-util.cpp
    src/gl/stb-image.cpp
    src/util/log-util.cpp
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
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(EDGE_LIGHTING_GLM_DIR "${EDGE_LIGHTING_GLM_DIR}" PARENT_SCOPE)
endif()

# The two header roots (E2; the GL kit folded into include/gl on 2026-12-24):
#   include/         PUBLIC. Every header OUTSIDE include/gl includes no GL
#                    header: a host with its own GL headers (or glad) can include
#                    all of them in any order. include/gl is the GL kit: the GL
#                    wrappers (ShaderProgram, Framebuffer, ...), GLState,
#                    BindSharedBuffer, gl-header.h and the capture helpers. It
#                    includes glad's header, so a host that includes it links
#                    its own glad (in this tree: `glad`) and includes no other
#                    GL header.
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
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/internal
        ${SHADER_GEN_DIR}
        ${EXTERNAL_INC_DIR}
)

add_dependencies(edge-lighting edge-lighting-shaders)

# Everything a tool or a test needs to reach the library's internals: the
# concrete renderers and the generated shaders.h. NOT FOR HOSTS. (lib/src
# holds only definitions: every header is under include or internal.)
add_library(edge-lighting-internal INTERFACE)
target_include_directories(edge-lighting-internal INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/internal>
    $<BUILD_INTERFACE:${SHADER_GEN_DIR}>
)
target_link_libraries(edge-lighting-internal INTERFACE edge-lighting)
# In-tree only: tools and tests are hosts that own this glad. Configured alone
# there is no glad target, and a host links its own.
if(TARGET glad)
    target_link_libraries(edge-lighting-internal INTERFACE glad)
endif()

edge_lighting_set_warnings(edge-lighting)
