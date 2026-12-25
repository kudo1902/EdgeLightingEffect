# neon-guide-figures - renders every image in docs/guides/neon-onboarding-guide.md.
#
# In-tree only: configure the repo with
#     cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
# and run build/tools/neon-guide-figures/neon-guide-figures. It links the
# STATIC library on purpose: the pass figures watch the renderer through the
# glad function pointers that library calls, which a shared build would keep
# private. See README.md.

add_executable(neon-guide-figures
    src/main.cpp
    src/figures.cpp
    src/canvas.cpp
    ../common/pass-recorder.cpp
)

# The pass recorder is shared with neon-scale-check.
# It needs the generated shaders.h.
target_include_directories(neon-guide-figures PRIVATE ../common ${EDGE_LIGHTING_GENERATED_DIR})

# Where the figures go by default: this checkout's docs.
target_compile_definitions(neon-guide-figures PRIVATE
    DOCS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../docs"
)

target_link_libraries(neon-guide-figures PRIVATE
    edge-lighting
    glad # the tool is a host: it owns glad
    glfw
)

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake. The guard is for
# the tool built standalone, outside this tree.
if(COMMAND edge_lighting_set_warnings)
    edge_lighting_set_warnings(neon-guide-figures)
endif()
