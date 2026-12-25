# glad, GLFW and ImGui, for this repository's own hosts: the demo, the tools and the
# tests. The library ships and links none of them, so the root includes this
# only when it builds one of the three.
include_guard(GLOBAL)

# ---------------------------------------------------------------------------
# macOS GLFW architecture selection
# ---------------------------------------------------------------------------
# Prebuilt GLFW dylibs live under external/lib/{arm64,x86_64,universal}. Pick
# the slice that matches the target arch so the binary links and runs on both
# Apple Silicon and Intel:
#   - honour an explicit CMAKE_OSX_ARCHITECTURES (a multi-arch value like
#     "arm64;x86_64" selects the universal slice)
#   - otherwise fall back to the host processor (CMAKE_HOST_SYSTEM_PROCESSOR
#     reports arm64 on Apple Silicon, x86_64 on Intel).
if(APPLE)
    if(CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _osx_arch_count)
        if(_osx_arch_count GREATER 1)
            set(GLFW_ARCH "universal")
        else()
            set(GLFW_ARCH "${CMAKE_OSX_ARCHITECTURES}")
        endif()
    else()
        set(GLFW_ARCH "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()

    if(NOT GLFW_ARCH MATCHES "^(arm64|x86_64|universal)$")
        message(FATAL_ERROR "Unsupported macOS arch for GLFW: '${GLFW_ARCH}' "
                            "(expected arm64, x86_64, or a universal build)")
    endif()

    set(EXTERNAL_LIB_DIR ${EXTERNAL_DIR}/lib/${GLFW_ARCH})
    message(STATUS "EdgeLightingEffect: GLFW arch = ${GLFW_ARCH}")
else()
    set(EXTERNAL_LIB_DIR ${EXTERNAL_DIR}/lib/universal)
endif()

# GLAD library
add_library(glad STATIC ${EXTERNAL_SRC_DIR}/glad.c)
target_include_directories(glad PUBLIC ${EXTERNAL_INC_DIR})
target_link_libraries(glad PRIVATE ${CMAKE_DL_LIBS})

# GLFW library
add_library(glfw SHARED IMPORTED)
set_target_properties(glfw PROPERTIES
    IMPORTED_LOCATION "${EXTERNAL_LIB_DIR}/libglfw.3.dylib"
    INTERFACE_INCLUDE_DIRECTORIES "${EXTERNAL_INC_DIR}"
)

# ImGui: the core, which the field-panel test runs with no window or GL context,
# and the GLFW + OpenGL 3 backends the demo adds. Built only when something links
# them.
set(_imgui_dir "${EXTERNAL_INC_DIR}/imgui")
add_library(imgui STATIC EXCLUDE_FROM_ALL
    ${_imgui_dir}/imgui.cpp
    ${_imgui_dir}/imgui_draw.cpp
    ${_imgui_dir}/imgui_tables.cpp
    ${_imgui_dir}/imgui_widgets.cpp
)
target_include_directories(imgui PUBLIC ${_imgui_dir})
add_library(imgui-backends STATIC EXCLUDE_FROM_ALL
    ${_imgui_dir}/imgui_impl_glfw.cpp
    ${_imgui_dir}/imgui_impl_opengl3.cpp
)
target_link_libraries(imgui-backends PUBLIC imgui glfw)
