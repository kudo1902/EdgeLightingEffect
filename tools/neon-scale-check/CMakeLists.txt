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

# Where a header lives differs between checkouts. Today every header is under
# lib/include, as before E2. Between E2 and 2026-12-25 the concrete renderers'
# were under lib/internal, and until 2026-12-24 the GL kit's were under
# lib/gl-kit/include.
# el_find_header looks in the three, in that order of specificity, and falls
# back to the lib/include path (which then does not exist) so a probe for a
# header an old checkout lacks simply finds nothing.
if(EL_ROOT)
    set(_el_checkout "${EL_ROOT}")
else()
    set(_el_checkout "${CMAKE_CURRENT_SOURCE_DIR}/../..")
endif()
# Headers whose include name changed (core/ split into core/, config/ and
# buffer/ on 2026-12-24 too): the GL kit's util/ headers
# became gl/ and the renderer headers moved into one folder per layer
# (2026-12-24). Each entry is "new|old". The tool's sources use the new names;
# built standalone against a checkout from before, a forwarding header per name
# (below) maps each new name to the old file, and el_find_header falls back to
# the old name.
set(_el_renamed_headers
    "renderer/debug/debug-renderer.h|renderer/debug-renderer.h"
    "renderer/droplets/droplets-renderer.h|renderer/droplets-renderer.h"
    "renderer/droplets/droplets-tuning.h|renderer/droplets-tuning.h"
    "renderer/lens-flare/lens-flare-key.h|renderer/lens-flare-key.h"
    "renderer/lens-flare/lens-flare-renderer.h|renderer/lens-flare-renderer.h"
    "renderer/lens-flare/lens-flare-tuning.h|renderer/lens-flare-tuning.h"
    "renderer/lut/base-lut.h|renderer/base-lut.h"
    "renderer/lut/gradient-ring-lut.h|renderer/gradient-ring-lut.h"
    "renderer/lut/span-atlas-lut.h|renderer/span-atlas-lut.h"
    "renderer/neon/mesh-upload.h|renderer/mesh-upload.h"
    "renderer/neon/neon-batch-block.h|renderer/neon-batch-block.h"
    "renderer/neon/neon-batch-cells.h|renderer/neon-batch-cells.h"
    "renderer/neon/neon-batch-tiles.h|renderer/neon-batch-tiles.h"
    "renderer/neon/neon-formats.h|renderer/neon-formats.h"
    "renderer/neon/neon-inputs.h|renderer/neon-inputs.h"
    "renderer/neon/neon-instance-retry.h|renderer/neon-instance-retry.h"
    "renderer/neon/neon-instance.h|renderer/neon-instance.h"
    "renderer/neon/neon-passes.h|renderer/neon-passes.h"
    "renderer/neon/neon-programs.h|renderer/neon-programs.h"
    "renderer/neon/neon-rect-block.h|renderer/neon-rect-block.h"
    "renderer/neon/neon-rect-state.h|renderer/neon-rect-state.h"
    "renderer/neon/neon-rect-targets.h|renderer/neon-rect-targets.h"
    "renderer/neon/neon-rect-types.h|renderer/neon-rect-types.h"
    "renderer/neon/neon-renderer.h|renderer/neon-renderer.h"
    "renderer/neon/neon-shade-uniforms.h|renderer/neon-shade-uniforms.h"
    "renderer/neon/neon-tuning.h|renderer/neon-tuning.h"
    "renderer/neon/neon-uniforms.h|renderer/neon-uniforms.h"
    "renderer/spotlight/spotlight-renderer.h|renderer/spotlight-renderer.h"
    "renderer/spotlight/spotlight-tuning.h|renderer/spotlight-tuning.h"
    "buffer/format-tier-walk.h|core/format-tier-walk.h"
    "buffer/scaled-target.h|core/scaled-target.h"
    "buffer/shared-buffer-registry.h|core/shared-buffer-registry.h"
    "buffer/shared-buffer-view.h|core/shared-buffer-view.h"
    "buffer/shared-buffer.h|core/shared-buffer.h"
    "config/capacities.h|core/capacities.h"
    "config/color-transition.h|core/color-transition.h"
    "config/config-fields.h|core/config-fields.h"
    "config/config.h|core/config.h"
    "animation/animation-group.h|animation/animation.h"
    "gl/capture-util.h|util/capture-util.h"
    "gl/gl-utils.h|util/gl-utils.h"
    "gl/stb-image.h|util/stb-image.h"
)

# Splits a "new|old" entry of _el_renamed_headers.
macro(el_split_renamed ENTRY NEW OLD)
    string(FIND "${ENTRY}" "|" _el_bar)
    string(SUBSTRING "${ENTRY}" 0 ${_el_bar} ${NEW})
    math(EXPR _el_from "${_el_bar} + 1")
    string(SUBSTRING "${ENTRY}" ${_el_from} -1 ${OLD})
endmacro()

function(el_find_header OUT REL)
    set(_names "${REL}")
    foreach(_entry ${_el_renamed_headers})
        el_split_renamed("${_entry}" _new _old)
        if(_new STREQUAL REL)
            list(APPEND _names "${_old}")
        endif()
    endforeach()
    foreach(_name ${_names})
        foreach(_dir lib/internal lib/gl-kit/include lib/include)
            if(EXISTS "${_el_checkout}/${_dir}/${_name}")
                set(${OUT} "${_el_checkout}/${_dir}/${_name}" PARENT_SCOPE)
                return()
            endif()
        endforeach()
    endforeach()
    set(${OUT} "${_el_checkout}/lib/include/${REL}" PARENT_SCOPE)
endfunction()

# Whether any header of the checkout has a line matching REGEX. The probes below
# ask this rather than reading one named file: a header split moved a symbol out
# of the file a probe read and the mode vanished, or the build broke.
function(el_checkout_has OUT REGEX)
    set(${OUT} FALSE PARENT_SCOPE)
    foreach(_dir lib/include lib/internal lib/gl-kit/include)
        file(GLOB_RECURSE _headers "${_el_checkout}/${_dir}/*.h")
        foreach(_header ${_headers})
            file(STRINGS "${_header}" _hit REGEX "${REGEX}" LIMIT_COUNT 1)
            if(_hit)
                set(${OUT} TRUE PARENT_SCOPE)
                return()
            endif()
        endforeach()
    endforeach()
endfunction()

if(NOT TARGET edge-lighting)
    set(_el_standalone TRUE)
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
    # Every header root the checkout has: lib/include, and lib/internal and
    # lib/gl-kit/include where it is from between. The tool links glad itself
    # (the library ships none since E2; before it the static library carried
    # no glad object either - it was linked from here - so the same line serves
    # both).
    set(_el_inc_dirs "")
    foreach(_dir lib/include lib/internal lib/gl-kit/include lib/src)
        if(EXISTS "${EL_ROOT}/${_dir}")
            list(APPEND _el_inc_dirs "${EL_ROOT}/${_dir}")
        endif()
    endforeach()
    list(REMOVE_ITEM _el_inc_dirs "${EL_ROOT}/lib/src")
    # A checkout from before a rename: forward each new name to the old file.
    set(_el_compat "${CMAKE_CURRENT_BINARY_DIR}/el-compat")
    foreach(_entry ${_el_renamed_headers})
        el_split_renamed("${_entry}" _new _old)
        set(_has_new FALSE)
        foreach(_dir ${_el_inc_dirs})
            if(EXISTS "${_dir}/${_new}")
                set(_has_new TRUE)
            endif()
        endforeach()
        if(NOT _has_new)
            file(WRITE "${_el_compat}/${_new}" "// Generated: ${_new} is ${_old} in this checkout.\n#include \"${_old}\"\n")
        endif()
    endforeach()
    if(EXISTS "${_el_compat}")
        list(APPEND _el_inc_dirs "${_el_compat}")
    endif()
    add_library(edge-lighting STATIC IMPORTED)
    set_target_properties(edge-lighting PROPERTIES
        IMPORTED_LOCATION "${EL_BUILD}/lib/libedge-lighting.a"
        INTERFACE_INCLUDE_DIRECTORIES "${_el_inc_dirs};${EL_BUILD}/lib/generated;${EL_ROOT}/external/include"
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

# Which modes are built.
#
# In this tree (the library is a target of the same configure) EVERY mode is built
# and its macro defined, unconditionally: a library symbol a mode needs that has
# been renamed or moved is then a compile error, never a mode that quietly
# vanishes (audit I113). The feature probes below run ONLY standalone, against
# another checkout's headers (EL_ROOT), where a mode the old library cannot
# support has to be left out and EL_TOOLS_PRE_SHAPES keeps the data layer in its
# pre-E1 form.
if(NOT _el_standalone)
    target_sources(neon-scale-check PRIVATE
        src/sequence.cpp src/mirrors.cpp src/shapes-check.cpp src/instances.cpp src/notch.cpp src/batch-reference.cpp
        src/animation-target.cpp
        src/presets.cpp src/presets-cases.cpp src/presets-cases-common.cpp src/presets-cases-restore.cpp
        src/flare-reuse.cpp src/host.cpp src/host-state.cpp
        src/context-loss.cpp src/gl-tracker.cpp src/uniforms-check.cpp
        src/spotlight-reuse.cpp src/state-calls.cpp)
    target_compile_definitions(neon-scale-check PRIVATE
        NEON_SCALE_CHECK_SEQUENCE=1 NEON_SCALE_CHECK_MIRRORS=1 NEON_SCALE_CHECK_INSTANCES=1
        NEON_SCALE_CHECK_BATCH_REFERENCE=1
        NEON_SCALE_CHECK_ANIMATION_TARGET=1 NEON_SCALE_CHECK_PRESETS=1
        NEON_SCALE_CHECK_FLARE_REUSE=1 NEON_SCALE_CHECK_HOST=1 NEON_SCALE_CHECK_HOST_STATE=1
        NEON_SCALE_CHECK_CONTEXT_LOSS=1 NEON_SCALE_CHECK_UNIFORMS=1)
    # `animation-target` is CPU only (no window, no GL context: it drives
    # Config and the animations alone), so ctest runs it with the unit tests
    # rather than leaving it to whoever remembers to run the GL tool (I128).
    add_test(NAME animation-target COMMAND neon-scale-check animation-target)
else()
    # `sequence` needs NeonRenderer::SetBypass, which a checkout from before it
    # does not have: built standalone against one, the tool is built without it.
    el_checkout_has(_el_has_bypass "NeonBypass")
    if(_el_has_bypass)
        target_sources(neon-scale-check PRIVATE src/sequence.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_SEQUENCE=1)
    endif()

    # `mirrors` needs the NeonBypass shortcut bits AND the library's private
    # NeonGeometry headers (to ask whether a shortcut engages for a config), which
    # a checkout from before them does not have.
    # They are under lib/include; an older checkout has them under lib/internal
    # or, before that, lib/src.
    if(EL_ROOT)
        set(_el_root "${EL_ROOT}")
    else()
        set(_el_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    endif()
    if(EXISTS "${_el_root}/lib/include/renderer/neon/neon-geometry.h")
        set(_el_src "${_el_root}/lib/include")
    elseif(EXISTS "${_el_root}/lib/internal/renderer/neon/neon-geometry.h")
        set(_el_src "${_el_root}/lib/internal")
    else()
        set(_el_src "${_el_root}/lib/src")
    endif()
    el_checkout_has(_el_has_shortcuts "GLOW_COVER_UNREAD")
    if(_el_has_shortcuts AND EXISTS "${_el_src}/renderer/neon/neon-geometry.h")
        target_sources(neon-scale-check PRIVATE src/mirrors.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_MIRRORS=1)
        target_include_directories(neon-scale-check PRIVATE "${_el_src}")
    endif()

    # E1's shapes (Config::shapes). A checkout from before them keeps a rect's outline
    # on the rect: the tool is then built with EL_TOOLS_PRE_SHAPES, which makes
    # tools/common/config-shapes.h read and write the outline there, and without the
    # `shapes` mode and the shape cases of `animation-target` and `presets`.
    el_checkout_has(_el_has_shapes "} Shape;")
    if(_el_has_shapes)
        target_sources(neon-scale-check PRIVATE src/shapes-check.cpp)
    else()
        target_compile_definitions(neon-scale-check PRIVATE EL_TOOLS_PRE_SHAPES=1)
    endif()

    # `instances` needs NeonRectConfig (the per-rect group), which a checkout from before the
    # several-rects neon does not have.
    el_checkout_has(_el_has_extra_neons "NeonRectConfig")
    if(_el_has_extra_neons)
        target_sources(neon-scale-check PRIVATE src/instances.cpp src/notch.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_INSTANCES=1)
    endif()

    # `batch-reference` needs the summed neon's crossing tiles (C4 of the batch
    # plan, NeonBypass::CROSSING_TILES). Until 2026-12-24 its call was compiled
    # with `instances` while its source was never added here, so every
    # standalone build failed to link.
    el_checkout_has(_el_has_crossing_tiles "CROSSING_TILES")
    if(_el_has_crossing_tiles)
        target_sources(neon-scale-check PRIVATE src/batch-reference.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_BATCH_REFERENCE=1)
    endif()

    # `animation-target` needs Animation::SetNeonTarget (step 5 of the multi-rect plan).
    el_find_header(_el_animation_header animation/animation.h)
    file(STRINGS "${_el_animation_header}" _el_has_neon_target REGEX "SetNeonTarget")
    if(_el_has_neon_target)
        target_sources(neon-scale-check PRIVATE src/animation-target.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_ANIMATION_TARGET=1)
    endif()

    # `presets` needs the field table (config-fields.h) to dump every leaf of the active config.
    el_find_header(_el_fields_header config/config-fields.h)
    if(EXISTS "${_el_fields_header}" AND _el_has_neon_target)
        target_sources(neon-scale-check PRIVATE src/presets.cpp src/presets-cases.cpp src/presets-cases-common.cpp src/presets-cases-restore.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_PRESETS=1)
    endif()

    # `flare-reuse` needs LensFlareRenderer::SetBypass, likewise.
    el_find_header(_el_flare_header renderer/lens-flare/lens-flare-renderer.h)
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
    el_find_header(_el_frame_header renderer/frame-context.h)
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
        el_find_header(_el_gl_state_header gl/gl-state.h)
        if(EXISTS "${_el_gl_state_header}")
            target_sources(neon-scale-check PRIVATE src/host-state.cpp)
            target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_HOST_STATE=1)
        endif()
    endif()

    # `context-loss` (D6) needs EdgeLightingEffect::OnContextLost.
    el_find_header(_el_effect_header core/edge-lighting.h)
    file(STRINGS "${_el_effect_header}" _el_has_context_loss REGEX "OnContextLost")
    if(_el_has_context_loss)
        target_sources(neon-scale-check PRIVATE src/context-loss.cpp src/gl-tracker.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_CONTEXT_LOSS=1)
    endif()

    # `uniforms` needs ShaderProgram::SetResolveObserver (the uniform handles, D5).
    el_find_header(_el_shader_program_header gl/shader-program.h)
    file(STRINGS "${_el_shader_program_header}" _el_has_resolve_observer REGEX "SetResolveObserver")
    if(_el_has_resolve_observer)
        target_sources(neon-scale-check PRIVATE src/uniforms-check.cpp)
        target_compile_definitions(neon-scale-check PRIVATE NEON_SCALE_CHECK_UNIFORMS=1)
    endif()
endif()

# `partition` watches the renderer's draws through the pass recorder shared
# with neon-guide-figures. It needs the generated shaders.h (the recorder
# replays draws through the library's own neon.vert), which is why the
# standalone target above carries EL_BUILD/lib/generated.
target_include_directories(neon-scale-check PRIVATE ../common ${EDGE_LIGHTING_GENERATED_DIR})

# Where `check` finds the page's committed images by default: this checkout's
# docs, whichever library the tool is linked against.
target_compile_definitions(neon-scale-check PRIVATE
    DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../docs"
)

target_link_libraries(neon-scale-check PRIVATE
    edge-lighting
    glad # the tool is a host: it owns glad
    glfw
)

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake. The guard is for
# the tool built standalone, outside this tree.
if(COMMAND edge_lighting_set_warnings)
    edge_lighting_set_warnings(neon-scale-check)
endif()
