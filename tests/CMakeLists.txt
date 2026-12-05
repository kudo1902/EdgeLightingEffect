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
)

target_link_libraries(edge-lighting-tests PRIVATE edge-lighting GTest::gtest_main)

# lib/src is private to the library; later steps test its internal headers
# (for example renderer/neon/neon-geometry.h).
target_include_directories(edge-lighting-tests PRIVATE ${PROJECT_SOURCE_DIR}/lib/src)

gtest_discover_tests(edge-lighting-tests)
