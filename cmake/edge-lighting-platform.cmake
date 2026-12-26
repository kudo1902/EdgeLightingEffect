# What the root CMakeLists.txt and lib/CMakeLists.txt both need, in one place so
# lib/ can be configured on its own (cmake -S lib) and still agree with the root
# (I129): the platform, the GLSL version line, the compile-time log threshold
# and the paths to the vendored external/ tree. Every path variable keeps a
# value the caller already set.
include_guard(GLOBAL)

get_filename_component(EDGE_LIGHTING_ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# macOS  -> desktop OpenGL Core 3.3 (GLAD loader)
# Windows -> OpenGL ES 3.0 (GLAD-GLES2 loader, typically against ANGLE)
# Linux  -> OpenGL ES 3.0 (native <GLES3/gl3.h>, link-time symbols)
#
# Each platform contributes:
#  - one compile definition, for the library's and the demo's own sources. It
#    stays PRIVATE: its name is too generic to hand to a host, and gl-header.h
#    works the platform out from the compiler without it
#  - the GLSL version line handed to the shader preprocessor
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

message(STATUS "EdgeLightingEffect: ${PLATFORM_DEFINE} (${GLSL_VERSION})")

# ---------------------------------------------------------------------------
# Compile-time log threshold
# ---------------------------------------------------------------------------
# A LOG_x below it is compiled out: no code, no format string in the binary and
# its arguments are never evaluated. The macros live in a public header and
# inline functions use them, so a host that compiled them at another level would
# break the one-definition rule: lib/CMakeLists.txt puts
# EDGE_LIGHTING_LOG_LEVEL_VALUE on the edge-lighting target as a PUBLIC
# definition. AUTO is DEBUG in a Debug build and INFO otherwise; ERROR can not be
# switched off (it feeds the last error). A runtime threshold sits on top
# (Util::SetLogLevel).
set(EDGE_LIGHTING_LOG_LEVEL "AUTO" CACHE STRING "Compile-time log threshold: AUTO, DEBUG, INFO, WARN or ERROR")
set_property(CACHE EDGE_LIGHTING_LOG_LEVEL PROPERTY STRINGS AUTO DEBUG INFO WARN ERROR)
if(EDGE_LIGHTING_LOG_LEVEL STREQUAL "AUTO")
    set(EDGE_LIGHTING_LOG_LEVEL_VALUE "$<IF:$<CONFIG:Debug>,0,1>")
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "DEBUG")
    set(EDGE_LIGHTING_LOG_LEVEL_VALUE 0)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "INFO")
    set(EDGE_LIGHTING_LOG_LEVEL_VALUE 1)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "WARN")
    set(EDGE_LIGHTING_LOG_LEVEL_VALUE 2)
elseif(EDGE_LIGHTING_LOG_LEVEL STREQUAL "ERROR")
    set(EDGE_LIGHTING_LOG_LEVEL_VALUE 3)
else()
    message(FATAL_ERROR "EDGE_LIGHTING_LOG_LEVEL must be AUTO, DEBUG, INFO, WARN or ERROR")
endif()

# Paths into the vendored third-party tree.
if(NOT DEFINED EXTERNAL_DIR)
    set(EXTERNAL_DIR "${EDGE_LIGHTING_ROOT_DIR}/external")
endif()
if(NOT DEFINED EXTERNAL_INC_DIR)
    set(EXTERNAL_INC_DIR "${EXTERNAL_DIR}/include")
endif()
if(NOT DEFINED EXTERNAL_SRC_DIR)
    set(EXTERNAL_SRC_DIR "${EXTERNAL_DIR}/src")
endif()
