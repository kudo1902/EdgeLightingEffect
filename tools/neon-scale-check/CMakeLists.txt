# neon-scale-check - the neon's gates, and the harness behind
# docs/pages/neon-resolution-scale-comparison.html.
#
# In-tree only: configure the repo with
#     cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
# To compare with another commit, check it out in a worktree and build its own
# tool there: see README.md, "Comparing two commits".

add_executable(neon-scale-check
    src/main.cpp
    src/harness.cpp
    src/animation-target.cpp
    src/batch-reference.cpp
    src/clock-check.cpp
    src/context-loss.cpp
    src/cover-diff.cpp
    src/flare-reuse.cpp
    src/gl-tracker.cpp
    src/host.cpp
    src/host-state.cpp
    src/instances.cpp
    src/instances-recovery.cpp
    src/mirrors.cpp
    src/notch.cpp
    src/page.cpp
    src/partition.cpp
    src/presets.cpp
    src/presets-cases.cpp
    src/presets-cases-common.cpp
    src/presets-cases-restore.cpp
    src/sequence.cpp
    src/sequence-isolation.cpp
    src/sequence-random.cpp
    src/sequence-scripted.cpp
    src/shapes-check.cpp
    src/shared-buffer.cpp
    src/spotlight-reuse.cpp
    src/state-calls.cpp
    src/time.cpp
    src/uniforms-check.cpp
    src/wrap-check.cpp
    ../common/pass-recorder.cpp
)

# The pass recorder is shared with neon-guide-figures. It replays draws through
# the library's own quad.vert, hence the generated shaders.h.
target_include_directories(neon-scale-check PRIVATE ../common ${EDGE_LIGHTING_GENERATED_DIR})

# Where `check` finds the page's committed images by default.
target_compile_definitions(neon-scale-check PRIVATE
    DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../docs"
)

target_link_libraries(neon-scale-check PRIVATE
    edge-lighting
    glad # the tool is a host: it owns glad
    glfw
)

edge_lighting_set_warnings(neon-scale-check)

# `animation-target` is CPU only (no window, no GL context: it drives Config and
# the animations alone), so ctest runs it with the unit tests rather than leaving
# it to whoever remembers to run the GL tool (I128).
add_test(NAME animation-target COMMAND neon-scale-check animation-target)
