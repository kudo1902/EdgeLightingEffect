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
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_draw.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_tables.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_widgets.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_demo.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_impl_glfw.cpp
    ${CMAKE_SOURCE_DIR}/external/include/imgui/imgui_impl_opengl3.cpp
)

target_compile_definitions(edge-lighting-demo PRIVATE
    RES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../res"
)

target_include_directories(edge-lighting-demo PRIVATE
    ${EXTERNAL_INC_DIR}
    ${CMAKE_SOURCE_DIR}/external/include/imgui
)

target_link_libraries(edge-lighting-demo PRIVATE
    edge-lighting
    glad # the host owns glad: lib/include/gl needs it and the library ships none
    glfw
)

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake. The guard is for
# the tool built standalone, outside this tree.
if(COMMAND edge_lighting_set_warnings)
    edge_lighting_set_warnings(edge-lighting-demo)
endif()
