# CPU unit tests. No test may call a GL function: the binary links glad through
# edge-lighting but never creates a context. See README.md.
include(GoogleTest)

add_executable(edge-lighting-tests
    animation-compose-test.cpp
    animation-recipes-test.cpp
    animation-light-ids-test.cpp
    animation-restore-test.cpp
    animation-group-settings-test.cpp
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
    neon-glow-cover-layout-test.cpp
    neon-ring-field-layout-test.cpp
    neon-geometry-limits-test.cpp
    input-limits-test.cpp
    config-fields-test.cpp
    config-equality-test.cpp
    config-sanitize-test.cpp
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
    neon-shade-uniforms-test.cpp
    neon-rect-block-test.cpp
    neon-batch-cells-test.cpp
    neon-batch-tiles-test.cpp
    effect-reentry-test.cpp
    shape-reference-test.cpp
    format-tier-walk-test.cpp
    debug-hue-phase-test.cpp
    neon-instance-retry-test.cpp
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

# The completeness check of the Config field table: clang's record layouts of
# config.h against the table (tools/check-config-fields.py). Needs Python 3 and
# a clang. Without either, configuring fails (see the gate requirements below),
# unless EDGE_LIGHTING_ALLOW_SKIPPED_GATES is on; the sizeof tripwires in
# config-fields-test.cpp are then the first line of defence.
add_executable(config-field-paths config-field-paths.cpp)
target_link_libraries(config-field-paths PRIVATE edge-lighting)

find_package(Python3 COMPONENTS Interpreter)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(EDGE_LIGHTING_CLANG "${CMAKE_CXX_COMPILER}")
else()
    find_program(EDGE_LIGHTING_CLANG NAMES clang++)
endif()

# A gate that is not registered reports nothing, which reads as a pass. So a
# missing interpreter or clang is an error, naming what it would drop.
set(_python_gates "core-renderer-free, neon-isolation (+ self-test), shader-rules (+ self-test), no-emdash (+ self-test), exports-static, public-headers-closure, doc-links, core-renderer-free-self-test")
if(NOT Python3_FOUND)
    set(_gate_message "Python 3 not found: these ctest gates would not exist: ${_python_gates}, config-fields-completeness.")
elseif(NOT EDGE_LIGHTING_CLANG)
    set(_gate_message "no clang++ found: the ctest gate config-fields-completeness would not exist.")
endif()
if(_gate_message)
    if(EDGE_LIGHTING_ALLOW_SKIPPED_GATES)
        message(WARNING "${_gate_message} (EDGE_LIGHTING_ALLOW_SKIPPED_GATES is on.)")
    else()
        message(FATAL_ERROR "${_gate_message} Install it, or set -DEDGE_LIGHTING_ALLOW_SKIPPED_GATES=ON on a box that cannot have it.")
    endif()
endif()
add_subdirectory(public-headers)
if(Python3_FOUND AND EDGE_LIGHTING_CLANG)
    set(_fields_check_args
        --clang "${EDGE_LIGHTING_CLANG}"
        --config-header "${PROJECT_SOURCE_DIR}/lib/include/config/config.h"
        --paths-binary $<TARGET_FILE:config-field-paths>
        -I "${PROJECT_SOURCE_DIR}/lib/include"
        -I "${PROJECT_SOURCE_DIR}/external/include")
    if(CMAKE_OSX_SYSROOT)
        list(APPEND _fields_check_args --isysroot "${CMAKE_OSX_SYSROOT}")
    endif()
    add_test(NAME config-fields-completeness
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-config-fields.py" ${_fields_check_args})
endif()

# Core (core/, config/ and buffer/ in lib/src and lib/include)
# must not name a concrete renderer: adding a built-in layer touches
# builtin-renderers.cpp and a sub-config, never the effect.
if(Python3_FOUND)
    add_test(NAME core-renderer-free
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-core-renderer-free.py")
    add_test(NAME core-renderer-free-self-test
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-core-renderer-free.py" --self-test)
    # Every relative link, anchor and docs/ path in docs/ and the code comments.
    add_test(NAME doc-links
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-doc-links.py")
endif()

# Only the neon and the debug annotations read neon config (E1): the droplets,
# the lens flare and the spotlight follow a Shape by id.
if(Python3_FOUND)
    add_test(NAME neon-isolation
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-neon-isolation.py")
    add_test(NAME neon-isolation-self-test
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-neon-isolation.py" --self-test)
    # The shader rules desktop GL cannot catch (I127), and the em-dash ban.
    add_test(NAME shader-rules
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-shader-rules.py")
    add_test(NAME shader-rules-self-test
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-shader-rules.py" --self-test)
    add_test(NAME no-emdash
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-no-emdash.py")
    add_test(NAME no-emdash-self-test
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-no-emdash.py" --self-test)
endif()

# Every comment in lib/include through Doxygen, any warning a
# failure: a @ref to a renamed or removed symbol, a @p naming no parameter,
# bad markup. Doxygen is optional (cmake/edge-lighting-docs.cmake), so this gate
# exists only where it is installed; the configure log says when it is not.
if(DOXYGEN_FOUND)
    add_test(NAME doxygen-refs
        COMMAND Doxygen::doxygen "${EDGE_LIGHTING_DOXYFILE_CHECK}"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endif()

# The shader preprocessor's failure modes (E3): plain CMake, no Python.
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

# The demo's table-driven field panel, run headless (no GL context): ImGui's core
# sources are compiled in, the panel and the C++ backend come from the demo.
add_executable(field-panel-test
    field-panel-test.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/field-panel.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/panel-labels.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/panel-widgets.cpp
    ${PROJECT_SOURCE_DIR}/demo/src/config-field-backend.cpp
    ${PROJECT_SOURCE_DIR}/external/include/imgui/imgui.cpp
    ${PROJECT_SOURCE_DIR}/external/include/imgui/imgui_draw.cpp
    ${PROJECT_SOURCE_DIR}/external/include/imgui/imgui_tables.cpp
    ${PROJECT_SOURCE_DIR}/external/include/imgui/imgui_widgets.cpp
)
target_include_directories(field-panel-test PRIVATE
    ${PROJECT_SOURCE_DIR}/demo/src
    ${PROJECT_SOURCE_DIR}/external/include/imgui)
target_link_libraries(field-panel-test PRIVATE edge-lighting glad GTest::gtest_main)
gtest_discover_tests(field-panel-test)

# The library's symbol table (E2): the static library defines no glad symbol and
# holds no glad member.
if(Python3_FOUND)
    add_test(NAME exports-static
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-exports.py"
            --static $<TARGET_FILE:edge-lighting>)
endif()

# First-party warnings (I129): cmake/edge-lighting-warnings.cmake.
edge_lighting_set_warnings(edge-lighting-tests)
edge_lighting_set_warnings(pass-key-alloc-test)
edge_lighting_set_warnings(config-field-paths)
edge_lighting_set_warnings(field-panel-test)
