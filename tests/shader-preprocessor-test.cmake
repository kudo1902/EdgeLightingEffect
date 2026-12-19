# ctest for lib/shaders/generate-shaders.cmake (E3): the build must fail, naming
# the problem, on an include it cannot find, a cycle, a malformed directive and
# a leftover placeholder - and succeed, byte for byte, on a good tree. Run with
#   cmake -DGENERATOR=... -DWORK_DIR=... -P shader-preprocessor-test.cmake
cmake_minimum_required(VERSION 3.15)

function(run_case name shader_text chunk_text expect_ok expect_text)
    set(dir "${WORK_DIR}/${name}")
    file(REMOVE_RECURSE "${dir}")
    file(MAKE_DIRECTORY "${dir}/shaders" "${dir}/include")
    file(WRITE "${dir}/shaders/a.frag" "${shader_text}")
    file(WRITE "${dir}/shaders/chunk.glsl" "${chunk_text}")
    file(WRITE "${dir}/list.cmake" "set(EDGE_LIGHTING_SHADERS a.frag)\n")
    execute_process(
        COMMAND ${CMAKE_COMMAND} "-DGLSL_VERSION=#version 330 core"
            -DSHADER_DIR=${dir}/shaders -DINCLUDE_DIR=${dir}/include
            -DSHADER_LIST=${dir}/list.cmake -DOUTPUT=${dir}/out.h
            -DDEPFILE=${dir}/out.h.d -P "${GENERATOR}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(expect_ok)
        if(NOT rc EQUAL 0)
            message(FATAL_ERROR "${name}: expected success, got ${rc}: ${err}")
        endif()
        file(READ "${dir}/out.h" header)
        string(FIND "${header}" "${expect_text}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${name}: output lacks the expected text")
        endif()
        file(READ "${dir}/out.h.d" depfile)
        string(FIND "${depfile}" "chunk.glsl" dep_at)
        if(dep_at EQUAL -1)
            message(FATAL_ERROR "${name}: depfile does not list the included chunk")
        endif()
    else()
        if(rc EQUAL 0)
            message(FATAL_ERROR "${name}: expected a failure, got success")
        endif()
        string(FIND "${err}" "${expect_text}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${name}: error lacks '${expect_text}': ${err}")
        endif()
    endif()
endfunction()

# The chunk's own newline is kept and the directive line's newline follows it.
run_case(good "#include \"chunk.glsl\"\nvoid main() {}\n" "float c;\n" TRUE
    "R\"shadersrc(#version 330 core\nfloat c;\n\nvoid main() {}\n\n)shadersrc\"")
run_case(missing "#include \"nope.glsl\"\nvoid main() {}\n" "" FALSE "cannot find #include \"nope.glsl\"")
run_case(cycle "#include \"chunk.glsl\"\n" "#include \"chunk.glsl\"\n" FALSE "#include cycle")
run_case(malformed "#include <chunk.glsl>\n" "" FALSE "malformed #include")
run_case(placeholder "float a = @FOO@;\n" "" FALSE "leftover placeholder")
run_case(comment_placeholder "#include \"chunk.glsl\"\n// names @FOO@ only in a comment\n" "float c;\n" TRUE "@FOO@")
