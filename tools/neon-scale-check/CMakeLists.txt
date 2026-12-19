# neon-scale-check - the harness behind docs/pages/neon-resolution-scale-comparison.html.
#
# Two ways in:
#
#   In-tree (the usual one): configure the repo with
#       cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
#   and this links the library being built.
#
#   Standalone, against ANOTHER checkout's library - how the page measures a
#   commit from before this tool existed:
#       cmake -S tools/neon-scale-check -B build/neon-scale-check-other -G Ninja -DEL_ROOT=/path/to/checkout
#   EL_ROOT must already be built in EL_ROOT/build (libedge-lighting.a and
#   libglad.a). The tool only uses the public headers, which it takes from
#   EL_ROOT so they match that library.
#
# See README.md.

cmake_minimum_required(VERSION 3.15)

if(NOT TARGET edge-lighting)
    project(neon-scale-check CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Release)
    endif()

    set(EL_ROOT "" CACHE PATH "Checkout whose built library to link (standalone mode)")
    set(EL_BUILD "${EL_ROOT}/build" CACHE PATH "That checkout's build directory")
    if(NOT EL_ROOT OR NOT EXISTS "${EL_BUILD}/lib/libedge-lighting.a")
        message(FATAL_ERROR "neon-scale-check standalone: set EL_ROOT to a checkout built in "
                            "EL_ROOT/build (expected ${EL_BUILD}/lib/libedge-lighting.a)")
    endif()

    if(CMAKE_OSX_ARCHITECTURES)
        set(_el_arch "${CMAKE_OSX_ARCHITECTURES}")
    else()
        set(_el_arch "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()

    add_library(glad STATIC IMPORTED)
    set_target_properties(glad PROPERTIES IMPORTED_LOCATION "${EL_BUILD}/libglad.a")
    add_library(edge-lighting STATIC IMPORTED)
    set_target_properties(edge-lighting PROPERTIES
        IMPORTED_LOCATION "${EL_BUILD}/lib/libedge-lighting.a"
        INTERFACE_INCLUDE_DIRECTORIES "${EL_ROOT}/lib/include;${EL_BUILD}/lib/generated;${EL_ROOT}/external/include"
        INTERFACE_LINK_LIBRARIES glad
        INTERFACE_COMPILE_DEFINITIONS PLATFORM_MACOS
    )
    add_library(glfw SHARED IMPORTED)
    set_target_properties(glfw PROPERTIES
        IMPORTED_LOCATION "${EL_ROOT}/external/lib/${_el_arch}/libglfw.3.dylib"
        INTERFACE_INCLUDE_DIRECTORIES "${EL_ROOT}/external/include"
    )
endif()

add_executable(neon-scale-check
    src/main.cpp
    src/harness.cpp
    src/partition.cpp
    src/shared-buffer.cpp
    src/clock-check.cpp
    ../common/pass-recorder.cpp
)

# `sequence` needs NeonRenderer::SetBypass, which a checkout from before it
# does not have: built standalone against one, the tool is built without it.
if(EL_ROOT)
    set(_el_neon_header "${EL_ROOT}/lib/include/renderer/neon-renderer.h")
else()
    set(_el_neon_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/renderer/neon-renderer.h")
endif()
file(STRINGS "${_el_neon_header}" _el_has_bypass REGEX "NeonBypass")
if(_el_has_bypass)
    target_sources(neon-scale-check PRIVATE src/sequence.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_SEQUENCE=1)
endif()

# `mirrors` needs the NeonBypass shortcut bits AND the library's private
# NeonGeometry headers (to ask whether a shortcut engages for a config), which
# a checkout from before them does not have.
if(EL_ROOT)
    set(_el_src "${EL_ROOT}/lib/src")
else()
    set(_el_src "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/src")
endif()
file(STRINGS "${_el_neon_header}" _el_has_shortcuts REGEX "GLOW_COVER_UNREAD")
if(_el_has_shortcuts AND EXISTS "${_el_src}/renderer/neon/neon-geometry.h")
    target_sources(neon-scale-check PRIVATE src/mirrors.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_MIRRORS=1)
    target_include_directories(neon-scale-check PRIVATE "${_el_src}")
endif()

# `instances` needs NeonRectConfig (the per-rect group), which a checkout from before the
# several-rects neon does not have.
if(EL_ROOT)
    set(_el_config_header "${EL_ROOT}/lib/include/core/config.h")
else()
    set(_el_config_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/core/config.h")
endif()
file(STRINGS "${_el_config_header}" _el_has_extra_neons REGEX "NeonRectConfig")
if(_el_has_extra_neons)
    target_sources(neon-scale-check PRIVATE src/instances.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_INSTANCES=1)
endif()

# `animation-target` needs Animation::SetNeonTarget (step 5 of the multi-rect plan).
if(EL_ROOT)
    set(_el_animation_header "${EL_ROOT}/lib/include/animation/animation.h")
else()
    set(_el_animation_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/animation/animation.h")
endif()
file(STRINGS "${_el_animation_header}" _el_has_neon_target REGEX "SetNeonTarget")
if(_el_has_neon_target)
    target_sources(neon-scale-check PRIVATE src/animation-target.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_ANIMATION_TARGET=1)
endif()

# `presets` needs the field table (config-fields.h) to dump every leaf of the active config.
if(EL_ROOT)
    set(_el_fields_header "${EL_ROOT}/lib/include/core/config-fields.h")
else()
    set(_el_fields_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/core/config-fields.h")
endif()
if(EXISTS "${_el_fields_header}" AND _el_has_neon_target)
    target_sources(neon-scale-check PRIVATE src/presets.cpp src/presets-cases.cpp src/presets-cases-common.cpp src/presets-cases-restore.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_PRESETS=1)
endif()

# `flare-reuse` needs LensFlareRenderer::SetBypass, likewise.
if(EL_ROOT)
    set(_el_flare_header "${EL_ROOT}/lib/include/renderer/lens-flare-renderer.h")
else()
    set(_el_flare_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/renderer/lens-flare-renderer.h")
endif()
file(STRINGS "${_el_flare_header}" _el_flare_has_bypass REGEX "SetBypass")
if(_el_flare_has_bypass)
    target_sources(neon-scale-check PRIVATE src/flare-reuse.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_FLARE_REUSE=1)
endif()

# `spotlight-reuse` renders the spotlight at its reduced scales and prints a
# digest per frame; it needs nothing a library lacks.
target_sources(neon-scale-check PRIVATE src/spotlight-reuse.cpp)

# `state-calls` counts the fixed-function state calls of one frame through the
# glad pointers; it builds against any tree (before / after numbers).
target_sources(neon-scale-check PRIVATE src/state-calls.cpp)

# `host` drives EdgeLightingEffect::Render(fbo, origin, size) and the
# FrameContext the renderers take (C1), so it builds only against a library that
# has them.
if(EL_ROOT)
    set(_el_frame_header "${EL_ROOT}/lib/include/renderer/frame-context.h")
else()
    set(_el_frame_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/renderer/frame-context.h")
endif()
if(EXISTS "${_el_frame_header}")
    file(STRINGS "${_el_frame_header}" _el_has_frame_context REGEX "FrameContext")
endif()
if(_el_has_frame_context)
    target_sources(neon-scale-check PRIVATE src/host.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_HOST=1)
endif()

# The host-state cases of `host` (D4) need the library's GLState and
# EdgeLightingEffect::SetRestoreHostState.
if(_el_has_frame_context)
    if(EL_ROOT)
        set(_el_gl_state_header "${EL_ROOT}/lib/include/gl/gl-state.h")
    else()
        set(_el_gl_state_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/gl/gl-state.h")
    endif()
    if(EXISTS "${_el_gl_state_header}")
        target_sources(neon-scale-check PRIVATE src/host-state.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_HOST_STATE=1)
    endif()
endif()

# `context-loss` (D6) needs EdgeLightingEffect::OnContextLost.
if(EL_ROOT)
    set(_el_effect_header "${EL_ROOT}/lib/include/core/edge-lighting.h")
else()
    set(_el_effect_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/core/edge-lighting.h")
endif()
file(STRINGS "${_el_effect_header}" _el_has_context_loss REGEX "OnContextLost")
if(_el_has_context_loss)
    target_sources(neon-scale-check PRIVATE src/context-loss.cpp src/gl-tracker.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_CONTEXT_LOSS=1)
endif()

# `uniforms` needs ShaderProgram::SetResolveObserver (the uniform handles, D5).
if(EL_ROOT)
    set(_el_shader_program_header "${EL_ROOT}/lib/include/gl/shader-program.h")
else()
    set(_el_shader_program_header "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/include/gl/shader-program.h")
endif()
file(STRINGS "${_el_shader_program_header}" _el_has_resolve_observer REGEX "SetResolveObserver")
if(_el_has_resolve_observer)
    target_sources(neon-scale-check PRIVATE src/uniforms-check.cpp)
    target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_UNIFORMS=1)
endif()

# `partition` watches the renderer's draws through the pass recorder shared
# with neon-guide-figures. It needs the generated shaders.h (the recorder
# replays draws through the library's own neon.vert), which is why the
# standalone target above carries EL_BUILD/lib/generated.
target_include_directories(neon-scale-check PRIVATE ../common)

# Where `check` finds the page's committed images by default: this checkout's
# docs, whichever library the tool is linked against.
target_compile_definitions(neon-scale-check PRIVATE
    DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../docs"
)

target_link_libraries(neon-scale-check PRIVATE
    edge-lighting
    glfw
)
