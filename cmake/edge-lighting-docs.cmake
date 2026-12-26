# The header reference (docs/doxygen/Doxyfile), built by Doxygen when it is
# installed. Doxygen is optional: without it there is no `edge-lighting-docs`
# target and, with tests on, no `doxygen-refs` gate (see tests/CMakeLists.txt).
#
# The Doxyfile is written for the repository root (its paths are relative to
# it), so both runs use the source tree as their working directory and pull it
# in with @INCLUDE, overriding only where the output goes.

find_package(Doxygen QUIET)
if(NOT DOXYGEN_FOUND)
    message(STATUS "Doxygen not found: no edge-lighting-docs target, no doxygen-refs gate")
    return()
endif()

set(EDGE_LIGHTING_DOXYFILE "${PROJECT_SOURCE_DIR}/docs/doxygen/Doxyfile")

# `cmake --build <dir> --target edge-lighting-docs` writes
# <dir>/doxygen/html/index.html.
set(_docs_doxyfile "${CMAKE_BINARY_DIR}/doxygen/Doxyfile.html")
file(WRITE "${_docs_doxyfile}"
    "@INCLUDE = ${EDGE_LIGHTING_DOXYFILE}\n"
    "OUTPUT_DIRECTORY = ${CMAKE_BINARY_DIR}/doxygen\n")
add_custom_target(edge-lighting-docs
    COMMAND Doxygen::doxygen "${_docs_doxyfile}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Doxygen: ${CMAKE_BINARY_DIR}/doxygen/html/index.html"
    VERBATIM)

# The gate's run: XML only (the fastest output that still resolves every
# reference) and every warning an error. Registered by tests/CMakeLists.txt.
set(EDGE_LIGHTING_DOXYFILE_CHECK "${CMAKE_BINARY_DIR}/doxygen/Doxyfile.check")
file(WRITE "${EDGE_LIGHTING_DOXYFILE_CHECK}"
    "@INCLUDE = ${EDGE_LIGHTING_DOXYFILE}\n"
    "OUTPUT_DIRECTORY = ${CMAKE_BINARY_DIR}/doxygen/check\n"
    "GENERATE_HTML = NO\n"
    "GENERATE_XML = YES\n"
    "WARN_AS_ERROR = FAIL_ON_WARNINGS\n")
