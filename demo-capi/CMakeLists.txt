add_executable(edge-lighting-capi-demo
    src/main.cpp
    src/debug-ui.cpp
    src/border-color-picker.cpp
    src/capi-field-backend.cpp
    ${DEMO_COMMON_SOURCES}
    src/stb-image-impl.c
    ${EXTERNAL_INC_DIR}/imgui/imgui.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_draw.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_tables.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_widgets.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_demo.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_impl_glfw.cpp
    ${EXTERNAL_INC_DIR}/imgui/imgui_impl_opengl3.cpp
)

target_compile_definitions(edge-lighting-capi-demo PRIVATE
    RES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../res"
)

# Only the flat C ABI header is on the include path. The include tree under
# lib/include is deliberately absent so any accidental "#include "core/..."" or
# "renderer/..." fails at compile time - the guarantee that this demo drives
# the effect exclusively through el_*.
# demo-common (the shared table-driven panel) includes neither lib/include nor
# lib/capi, so it compiles here under the same guard.
target_include_directories(edge-lighting-capi-demo PRIVATE
    ${DEMO_COMMON_DIR}
    ${CMAKE_SOURCE_DIR}/lib/capi
    ${EXTERNAL_INC_DIR}
    ${EXTERNAL_INC_DIR}/imgui
)

target_link_libraries(edge-lighting-capi-demo PRIVATE
    edge-lighting-c
    glfw
    glad
)

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake. The guard is for
# the tool built standalone, outside this tree.
if(COMMAND edge_lighting_set_warnings)
    edge_lighting_set_warnings(edge-lighting-capi-demo)
endif()
