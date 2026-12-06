# CPU unit tests. No test may call a GL function: the binary links glad through
# edge-lighting but never creates a context. See README.md.
include(GoogleTest)

add_executable(edge-lighting-tests
    clock-test.cpp
    segment-utils-test.cpp
    color-utils-test.cpp
    geometry-utils-test.cpp
    config-test.cpp
    neon-geometry-test.cpp
    neon-glow-cover-layout-test.cpp
    neon-ring-field-layout-test.cpp
    config-fields-test.cpp
    config-equality-test.cpp
    capi-field-parity-test.cpp
)

# edge-lighting-c: only the C ABI's introspection exports are called (capi-field-parity-test.cpp).
target_link_libraries(edge-lighting-tests PRIVATE edge-lighting edge-lighting-c GTest::gtest_main)

# lib/src is private to the library; later steps test its internal headers
# (for example renderer/neon/neon-geometry.h).
target_include_directories(edge-lighting-tests PRIVATE ${PROJECT_SOURCE_DIR}/lib/src)

gtest_discover_tests(edge-lighting-tests)

# The completeness check of the Config field table: clang's record layouts of
# config.h against the table (tools/check-config-fields.py). Needs Python 3 and
# a clang; without either the check is skipped with a message, and the sizeof
# tripwires in config-fields-test.cpp remain as the first line of defence.
add_executable(config-field-paths config-field-paths.cpp)
target_link_libraries(config-field-paths PRIVATE edge-lighting)

find_package(Python3 COMPONENTS Interpreter)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(EDGE_LIGHTING_CLANG "${CMAKE_CXX_COMPILER}")
else()
    find_program(EDGE_LIGHTING_CLANG NAMES clang++)
endif()
if(Python3_FOUND AND EDGE_LIGHTING_CLANG)
    set(_fields_check_args
        --clang "${EDGE_LIGHTING_CLANG}"
        --config-header "${PROJECT_SOURCE_DIR}/lib/include/core/config.h"
        --paths-binary $<TARGET_FILE:config-field-paths>
        -I "${PROJECT_SOURCE_DIR}/lib/include"
        -I "${PROJECT_SOURCE_DIR}/external/include")
    if(CMAKE_OSX_SYSROOT)
        list(APPEND _fields_check_args --isysroot "${CMAKE_OSX_SYSROOT}")
    endif()
    add_test(NAME config-fields-completeness
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check-config-fields.py" ${_fields_check_args})
else()
    message(STATUS "config-fields-completeness skipped: needs Python 3 and clang")
endif()
