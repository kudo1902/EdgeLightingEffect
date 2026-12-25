cmake_minimum_required(VERSION 3.15)
project(EdgeLightingEffect C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Is this repository the project being configured, or has a host added it with
# add_subdirectory? A host gets the library alone: no demo, no glad or glfw target
# to clash with its own, and its build type left as it is.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_isTopLevel ON)
    include(cmake/edge-lighting-build-type.cmake)
else()
    set(_isTopLevel OFF)
endif()

option(EDGE_LIGHTING_BUILD_DEMO "Build the demo" ${_isTopLevel})
# Off by default: the harness behind docs/pages/neon-resolution-scale-comparison.html
# and a regression check for the neon's resolution scale, and the generator of
# docs/guides/neon-onboarding-guide.md's figures. Not part of the library or the
# demo. See tools/neon-scale-check/README.md and
# tools/neon-guide-figures/README.md.
option(EDGE_LIGHTING_BUILD_TOOLS "Build tools/neon-scale-check and tools/neon-guide-figures" OFF)
# Off by default: the CPU unit tests (GoogleTest, vendored in external/googletest,
# see external/googletest/VENDORED.md). They never need a GL context. Run with
# `ctest --test-dir build --output-on-failure`. See tests/README.md.
option(EDGE_LIGHTING_BUILD_TESTS "Build the GoogleTest CPU unit tests under tests/" OFF)
# The Python and clang gates (symbol tables, header closure, isolation, shader
# rules, field completeness, doc links) need Python 3 and a clang. With tests on
# and either missing, configuring FAILS, since a gate that is not registered
# reports nothing and looks like a pass. Turn this on only for a box that cannot
# have them: the same gates are then dropped with a warning.
option(EDGE_LIGHTING_ALLOW_SKIPPED_GATES "With tests on, warn instead of failing when Python 3 or clang is missing" OFF)

# Build everything position-independent, glad included. The library's own target
# asks for it in lib/CMakeLists.txt.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Platform / GL profile, the compile-time log threshold and the external/ paths
# are shared with lib/CMakeLists.txt (which can be configured on its own): see
# cmake/edge-lighting-platform.cmake.
include(cmake/edge-lighting-platform.cmake)
include(cmake/edge-lighting-warnings.cmake)

add_subdirectory(lib)

if(EDGE_LIGHTING_BUILD_DEMO OR EDGE_LIGHTING_BUILD_TOOLS OR EDGE_LIGHTING_BUILD_TESTS)
    include(cmake/edge-lighting-host-libs.cmake)
endif()

if(EDGE_LIGHTING_BUILD_DEMO)
    add_subdirectory(demo)
endif()

# The header reference: an `edge-lighting-docs` target when Doxygen is
# installed. See docs/doxygen/README.md.
include(cmake/edge-lighting-docs.cmake)

if(EDGE_LIGHTING_BUILD_TOOLS)
    # Before the subdirectory: tools/neon-scale-check registers a CPU-only ctest.
    enable_testing()
    add_subdirectory(tools/neon-scale-check)
    add_subdirectory(tools/neon-guide-figures)
endif()

if(EDGE_LIGHTING_BUILD_TESTS)
    enable_testing()
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    add_subdirectory(external/googletest ${CMAKE_BINARY_DIR}/external/googletest EXCLUDE_FROM_ALL)
    add_subdirectory(tests)
endif()
