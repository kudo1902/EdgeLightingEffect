# capi-check - headless round-trip of the C ABI's generic field surface
# (el-field.h, step B3 of docs/design/architecture-redesign-plan.md): every
# field through the typed set / get at its first and last index, every refusal
# (range, finiteness, type, index, collection size), and the collections.
#
# It links ONLY edge-lighting-c, never the static library, and includes only
# lib/capi - the same guard demo-capi has - so it can use nothing the ABI does
# not export. The staging calls touch no GL and run before el_effect_init*, so
# there is no window and no context.
add_executable(capi-check src/main.cpp)
target_include_directories(capi-check PRIVATE ${CMAKE_SOURCE_DIR}/lib/capi)
target_link_libraries(capi-check PRIVATE edge-lighting-c)
add_test(NAME capi-check COMMAND capi-check)
