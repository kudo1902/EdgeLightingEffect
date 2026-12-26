# A host, as small as one gets: it adds the library with add_subdirectory and
# links it. Configured on its own by tests/host-project-test.cmake, never by the
# repository's build.
#
# It sets no C++ standard, no build type and no log level on purpose: whatever
# the library's headers need has to arrive with the target.
cmake_minimum_required(VERSION 3.15)
project(EdgeLightingHost C CXX)

set(_build_type_before "${CMAKE_BUILD_TYPE}")

# EDGE_LIGHTING_DIR is what the host adds: the repository's lib/ or its root.
add_subdirectory("${EDGE_LIGHTING_DIR}" edge-lighting)

if(NOT "${CMAKE_BUILD_TYPE}" STREQUAL "${_build_type_before}")
    message(FATAL_ERROR "the library changed the host's CMAKE_BUILD_TYPE to '${CMAKE_BUILD_TYPE}'")
endif()
if(TARGET edge-lighting-demo)
    message(FATAL_ERROR "the library added its demo to the host's build")
endif()
get_target_property(_pic edge-lighting POSITION_INDEPENDENT_CODE)
if(NOT _pic)
    message(FATAL_ERROR "edge-lighting is not position-independent: it cannot go into a host's shared library")
endif()

# A host brings its own glad, under the obvious name.
add_library(glad STATIC "${HOST_GLAD_DIR}/src/glad.c")
target_include_directories(glad PUBLIC "${HOST_GLAD_DIR}/include")
target_link_libraries(glad PRIVATE ${CMAKE_DL_LIBS})

add_executable(host main.cpp)
target_link_libraries(host PRIVATE edge-lighting glad)
