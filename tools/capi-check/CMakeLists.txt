# capi-check - headless check of the C ABI's neon rect group (step 5 of
# docs/design/neon-multi-rect-plan.md): count, target, the per-rect setters and
# getters, the layer-wide calls, errors, el_effect_capture.
#
# It links ONLY edge-lighting-c, never the static library: both carry a copy of
# glad, and one binary holding two copies is not a configuration any host has.
# The one glad it links is the host's own, loaded the way demo-capi loads it.
# It includes only lib/capi, like demo-capi, so it can use nothing the ABI does
# not export. GLFW makes the hidden GL context the one capture round-trip needs.
add_executable(capi-check src/main.cpp)
target_include_directories(capi-check PRIVATE ${CMAKE_SOURCE_DIR}/lib/capi ${EXTERNAL_INC_DIR})
target_link_libraries(capi-check PRIVATE edge-lighting-c glfw glad)
