add_executable(edge-lighting-demo
    src/main.cpp
    src/debug-ui.cpp
    src/border-color-picker.cpp
    src/config-field-backend.cpp
    src/field-panel.cpp
    src/panel-labels.cpp
    src/panel-widgets.cpp
    src/animation-row.cpp
    src/background-panel.cpp
    src/color-picker-panel.cpp
    src/layer-order-panel.cpp
    src/panel-hooks.cpp
    src/spotlight-tools.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_draw.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_tables.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_widgets.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_demo.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_impl_glfw.cpp
    ${EXTERNAL_DIR}/include/imgui/imgui_impl_opengl3.cpp
)

target_compile_definitions(edge-lighting-demo PRIVATE
    ${PLATFORM_DEFINE}
    RES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../res"
)

target_include_directories(edge-lighting-demo PRIVATE
    ${EXTERNAL_INC_DIR}
    ${EXTERNAL_DIR}/include/imgui
)

target_link_libraries(edge-lighting-demo PRIVATE
    edge-lighting
    glad # the host owns glad: lib/include/gl needs it and the library ships none
    glfw
)

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake.
edge_lighting_set_warnings(edge-lighting-demo)
