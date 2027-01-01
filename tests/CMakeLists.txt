# CPU unit tests. No test may call a GL function: the binary links glad through
# edge-lighting but never creates a context. See README.md.
include(GoogleTest)

# A Python gate: el_add_python_gate(<name> <script under tools/> [args...]). A
# gate that is not registered reports nothing, which reads as a pass, so one that
# cannot run is recorded and the end of this file refuses to configure.
# `NEEDS <variable>` ahead of the arguments names anything else it needs.
find_package(Python3 COMPONENTS Interpreter)
function(el_add_python_gate name script)
    set(_args ${ARGN})
    set(_missing "")
    if(NOT Python3_FOUND)
        set(_missing "Python 3")
    endif()
    if("${ARGV2}" STREQUAL "NEEDS")
        list(REMOVE_AT _args 0 1)
        if(NOT ${ARGV3})
            list(APPEND _missing "${ARGV3}")
        endif()
    endif()
    if(_missing)
        string(REPLACE ";" ", " _missing "${_missing}")
        set_property(GLOBAL APPEND PROPERTY EL_SKIPPED_GATES "${name} (needs ${_missing})")
        return()
    endif()
    add_test(NAME ${name}
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/${script}" ${_args})
endfunction()

add_executable(edge-lighting-tests
    animation-compose-test.cpp
    animation-recipes-test.cpp
    animation-light-ids-test.cpp
    animation-restore-test.cpp
    animation-group-settings-test.cpp
    animation-group-cycle-test.cpp
    animation-owner-test.cpp
    modulator-cycle-test.cpp
    gl-free-construction-test.cpp
    clock-test.cpp
    droplets-band-test.cpp
    light-ids-test.cpp
    color-utils-test.cpp
    color-transition-test.cpp
    color-transition-effect-test.cpp
    geometry-utils-test.cpp
    config-test.cpp
    shapes-test.cpp
    neon-geometry-test.cpp
    mesh-upload-test.cpp
    neon-ring-motion-test.cpp
    base-lut-upload-test.cpp
    neon-glow-cover-layout-test.cpp
    neon-ring-field-layout-test.cpp
    neon-geometry-limits-test.cpp
    input-limits-test.cpp
    config-fields-test.cpp
    config-equality-test.cpp
    config-sanitize-test.cpp
    pending-config-test.cpp
    renderer-registry-test.cpp
    log-util-test.cpp
    log-util-compiled-out-test.cpp
    version-stamp-test.cpp
    gl-context-test.cpp
    scaled-target-test.cpp
    spotlight-strips-test.cpp
    lens-flare-key-test.cpp
    uniform-test.cpp
    pipeline-state-test.cpp
    gl-state-test.cpp
    pixel-store-scope-test.cpp
    neon-shade-uniforms-test.cpp
    neon-rect-block-test.cpp
    neon-batch-cells-test.cpp
    neon-batch-tiles-test.cpp
    effect-reentry-test.cpp
    shape-reference-test.cpp
    format-tier-walk-test.cpp
    framebuffer-failure-log-test.cpp
    debug-hue-phase-test.cpp
    neon-instance-retry-test.cpp
    neon-instance-config-test.cpp
    neon-registry-claim-test.cpp
)

# glad: the tests include GL headers (renderer/neon/, gl/), so like any host they
# link their own. They never create a context.
target_link_libraries(edge-lighting-tests PRIVATE edge-lighting glad GTest::gtest_main)

gtest_discover_tests(edge-lighting-tests)

# Its own executable: it replaces the global operator new to count allocations.
add_executable(pass-key-alloc-test pass-key-alloc-test.cpp)
target_link_libraries(pass-key-alloc-test PRIVATE edge-lighting glad GTest::gtest_main)
gtest_discover_tests(pass-key-alloc-test)

# PendingConfig between threads, under ThreadSanitizer. One file of its own: the
# flag has to be on everything that touches the shared config, and the class is
# header-only. PENDING_CONFIG_TSAN_BUILDS is false for a compiler without the
# sanitizer, and for a build already under another one, which excludes it.
include(CheckCXXSourceCompiles)
find_package(Threads REQUIRED)
set(_saved_required_flags "${CMAKE_REQUIRED_FLAGS}")
set(CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} -fsanitize=thread")
check_cxx_source_compiles("int main() { return 0; }" PENDING_CONFIG_TSAN_BUILDS)
set(CMAKE_REQUIRED_FLAGS "${_saved_required_flags}")
if(PENDING_CONFIG_TSAN_BUILDS)
    add_executable(pending-config-thread-test pending-config-thread-test.cpp)
    target_compile_options(pending-config-thread-test PRIVATE -fsanitize=thread -g)
    target_link_options(pending-config-thread-test PRIVATE -fsanitize=thread)
    target_link_libraries(pending-config-thread-test PRIVATE edge-lighting Threads::Threads)
    edge_lighting_set_warnings(pending-config-thread-test)
    add_test(NAME pending-config-tsan COMMAND pending-config-thread-test)
    # A sanitizer that reports nothing would pass the gate above: this one passes
    # only on the report of a race made on purpose.
    add_test(NAME pending-config-tsan-self-test COMMAND pending-config-thread-test --race)
    set_tests_properties(pending-config-tsan-self-test PROPERTIES
        PASS_REGULAR_EXPRESSION "WARNING: ThreadSanitizer: data race")
    # macOS aborts after a report by default, which ctest fails whatever was
    # printed; with it off a report is still a failing exit code.
    set_tests_properties(pending-config-tsan pending-config-tsan-self-test PROPERTIES
        ENVIRONMENT "TSAN_OPTIONS=abort_on_error=0"
        TIMEOUT 120)
else()
    set_property(GLOBAL APPEND PROPERTY EL_SKIPPED_GATES
        "pending-config-tsan (needs -fsanitize=thread, and no other sanitizer in the build)")
endif()

# The completeness check of the Config field table: clang's record layouts of
# config.h against the table (tools/check-config-fields.py). Needs Python 3 and
# a clang. Without either, configuring fails (see the end of this file), unless
# EDGE_LIGHTING_ALLOW_SKIPPED_GATES is on; the sizeof tripwires in
# config-fields-test.cpp are then the first line of defence.
add_executable(config-field-paths config-field-paths.cpp)
target_link_libraries(config-field-paths PRIVATE edge-lighting)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(EDGE_LIGHTING_CLANG "${CMAKE_CXX_COMPILER}")
else()
    find_program(EDGE_LIGHTING_CLANG NAMES clang++)
endif()

set(_fields_check_args
    --clang "${EDGE_LIGHTING_CLANG}"
    --config-header "${PROJECT_SOURCE_DIR}/lib/include/config/config.h"
    --paths-binary $<TARGET_FILE:config-field-paths>
    -I "${PROJECT_SOURCE_DIR}/lib/include"
    -I "${PROJECT_SOURCE_DIR}/external/include")
if(CMAKE_OSX_SYSROOT)
    list(APPEND _fields_check_args --isysroot "${CMAKE_OSX_SYSROOT}")
endif()
el_add_python_gate(config-fields-completeness check-config-fields.py
    NEEDS EDGE_LIGHTING_CLANG ${_fields_check_args})

add_subdirectory(public-headers)

# Core (core/, config/ and buffer/ in lib/src and lib/include)
# must not name a concrete renderer: adding a built-in layer touches
# builtin-renderers.cpp and a sub-config, never the effect.
el_add_python_gate(core-renderer-free check-core-renderer-free.py)
el_add_python_gate(core-renderer-free-self-test check-core-renderer-free.py --self-test)
# Only the neon and the debug annotations read neon config: the droplets, the lens
# flare and the spotlight follow a Shape by id.
el_add_python_gate(neon-isolation check-neon-isolation.py)
el_add_python_gate(neon-isolation-self-test check-neon-isolation.py --self-test)
# The shader rules desktop GL cannot catch.
el_add_python_gate(shader-rules check-shader-rules.py)
el_add_python_gate(shader-rules-self-test check-shader-rules.py --self-test)
el_add_python_gate(no-emdash check-no-emdash.py)
el_add_python_gate(no-emdash-self-test check-no-emdash.py --self-test)
# Every relative link, anchor and docs/ path in docs/ and the code comments.
el_add_python_gate(doc-links check-doc-links.py)
# The library's symbol table: the static library defines no glad symbol and holds no
# glad member.
el_add_python_gate(exports-static check-exports.py --static $<TARGET_FILE:edge-lighting>)

# Every comment in lib/include through Doxygen, any warning a
# failure: a @ref to a renamed or removed symbol, a @p naming no parameter,
# bad markup. Doxygen is optional (cmake/edge-lighting-docs.cmake), so this gate
# exists only where it is installed; the configure log says when it is not.
if(DOXYGEN_FOUND)
    add_test(NAME doxygen-refs
        COMMAND Doxygen::doxygen "${EDGE_LIGHTING_DOXYFILE_CHECK}"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endif()

# The shader preprocessor's failure modes: plain CMake, no Python.
add_test(NAME shader-preprocessor
    COMMAND ${CMAKE_COMMAND}
        -DGENERATOR=${PROJECT_SOURCE_DIR}/lib/shaders/generate-shaders.cmake
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/shader-preprocessor
        -P ${CMAKE_CURRENT_SOURCE_DIR}/shader-preprocessor-test.cmake)

# The library inside another project: a host that adds lib/ or the root, and lib/
# configured alone. Each configures (and `lib` builds) a tree of its own.
foreach(_mode lib root standalone)
    add_test(NAME host-project-${_mode}
        COMMAND ${CMAKE_COMMAND}
            -DMODE=${_mode}
            -DREPO_DIR=${PROJECT_SOURCE_DIR}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/host-project
            -DGENERATOR=${CMAKE_GENERATOR}
            -DC_COMPILER=${CMAKE_C_COMPILER}
            -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/host-project-test.cmake)
endforeach()

# The demo's table-driven field panel, run headless (no GL context): it
# links ImGui's core, and the panel and the C++ backend come from the demo.
add_executable(field-panel-test
    field-panel-test.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/field-panel.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/panel-labels.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/panel-widgets.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/shape-rect-model.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/panel-hooks.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/shape-rect-panel.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/config-field-backend.cpp
)
target_include_directories(field-panel-test PRIVATE ${PROJECT_SOURCE_DIR}/demo/src)
target_link_libraries(field-panel-test PRIVATE edge-lighting glad imgui GTest::gtest_main)
gtest_discover_tests(field-panel-test)

# First-party warnings: cmake/edge-lighting-warnings.cmake.
edge_lighting_set_warnings(edge-lighting-tests)
edge_lighting_set_warnings(pass-key-alloc-test)
edge_lighting_set_warnings(config-field-paths)
edge_lighting_set_warnings(field-panel-test)

# See el_add_python_gate. Last, so it names every gate that was left out,
# public-headers/ included.
get_property(_skipped_gates GLOBAL PROPERTY EL_SKIPPED_GATES)
if(_skipped_gates)
    string(REPLACE ";" "\n  " _skipped_gates "${_skipped_gates}")
    set(_gate_message "These ctest gates would not exist:\n  ${_skipped_gates}\n")
    if(EDGE_LIGHTING_ALLOW_SKIPPED_GATES)
        message(WARNING "${_gate_message}EDGE_LIGHTING_ALLOW_SKIPPED_GATES is on.")
    else()
        message(FATAL_ERROR "${_gate_message}Install what is missing, or set "
            "-DEDGE_LIGHTING_ALLOW_SKIPPED_GATES=ON on a box that cannot have it.")
    endif()
endif()
