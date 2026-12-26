# Build-time shader preprocessor (E3). Run as
#
#   cmake -DGLSL_VERSION=... -DSHADER_DIR=... -DINCLUDE_DIR=... \
#         -DSHADER_LIST=... -DOUTPUT=... [-DDEPFILE=...] -P generate-shaders.cmake
#
# from an add_custom_command in lib/CMakeLists.txt, so editing a shader, a
# chunk or a tuning header re-runs only this command - never a CMake configure.
# Plain CMake on purpose: no Python (or anything else) joins the build, which
# matters for the cross builds.
#
# GLSL has no #include, so this is the substitute. A shader file says
#
#     #include "neon/neon-common.glsl"         (found under SHADER_DIR)
#     #include "renderer/neon/neon-tuning.h"   (found under INCLUDE_DIR, the same
#                                          header the C++ renderers include)
#
# on a line of its own and the line's text is replaced by the named file's
# content, verbatim (the line's own newline stays, so a chunk that ends in a
# newline is followed by one blank line, as it always was). Every path is from
# one of those two roots, never relative to the including file. Includes nest and a
# cycle is an error. A define a program needs ahead of a chunk (the glow
# coverage bake's NEON_GLOW_COVER_BAKE) is a plain `#define` line in that
# program's file, between the includes.
#
# Each program becomes
#
#     static const char *const <NAME>_SRC = R"shadersrc(<GLSL_VERSION>
#     <the file, includes resolved>
#     )shadersrc";
#
# in OUTPUT (shaders.h). The build fails, naming the file and line, on an
# include that cannot be found, and on an `#include` or an `@NAME@` left in a
# generated source, since nothing substitutes one (a `//` comment line is
# exempt). With DEPFILE set it also writes a Ninja
# depfile naming every file it read, so a new #include needs no list edit.

cmake_minimum_required(VERSION 3.15)

foreach(_required GLSL_VERSION SHADER_DIR INCLUDE_DIR SHADER_LIST OUTPUT)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "generate-shaders: ${_required} is not set")
    endif()
endforeach()

include("${SHADER_LIST}")
if(NOT EDGE_LIGHTING_SHADERS)
    message(FATAL_ERROR "generate-shaders: ${SHADER_LIST} defines no EDGE_LIGHTING_SHADERS")
endif()

set(READ_FILES "")

# Finds `name` for an include in `from`; sets ${out} to its path.
function(find_include out name from line)
    foreach(dir "${SHADER_DIR}" "${INCLUDE_DIR}")
        if(EXISTS "${dir}/${name}" AND NOT IS_DIRECTORY "${dir}/${name}")
            set(${out} "${dir}/${name}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    message(FATAL_ERROR
        "generate-shaders: ${from}:${line}: cannot find #include \"${name}\" "
        "(looked in ${SHADER_DIR} and ${INCLUDE_DIR})")
endfunction()

# The 1-based line of offset `index` in `text`.
function(line_of out text index)
    string(SUBSTRING "${text}" 0 ${index} before)
    string(REGEX MATCHALL "\n" newlines "${before}")
    list(LENGTH newlines count)
    math(EXPR line "${count} + 1")
    set(${out} ${line} PARENT_SCOPE)
endfunction()

# Reads `path` and replaces each `#include "x"` line with x's resolved content.
# `stack` is the chain of files being expanded, for the cycle check. Every file
# read is recorded in the global property GEN_READ_FILES, for the depfile.
function(expand out path stack)
    list(FIND stack "${path}" seen)
    if(NOT seen EQUAL -1)
        string(REPLACE ";" " -> " chain "${stack};${path}")
        message(FATAL_ERROR "generate-shaders: #include cycle: ${chain}")
    endif()
    list(APPEND stack "${path}")
    set_property(GLOBAL APPEND PROPERTY GEN_READ_FILES "${path}")

    file(READ "${path}" text)
    set(result "")
    set(copied_to 0)      # text[0, copied_to) is already in result
    set(search_from 0)
    string(LENGTH "${text}" text_length)
    while(search_from LESS text_length)
        string(SUBSTRING "${text}" ${search_from} -1 tail)
        string(FIND "${tail}" "#include" rel)
        if(rel EQUAL -1)
            break()
        endif()
        math(EXPR at "${search_from} + ${rel}")
        math(EXPR search_from "${at} + 8")
        # Only a directive at the start of a line counts.
        if(NOT at EQUAL 0)
            math(EXPR prev "${at} - 1")
            string(SUBSTRING "${text}" ${prev} 1 prev_char)
            if(NOT "${prev_char}" STREQUAL "\n")
                continue()
            endif()
        endif()

        line_of(line "${text}" ${at})
        string(SUBSTRING "${text}" ${at} -1 from_directive)
        string(REGEX MATCH "^#include \"([^\"\n]+)\"[ \t]*\n" directive "${from_directive}")
        if("${directive}" STREQUAL "")
            message(FATAL_ERROR
                "generate-shaders: ${path}:${line}: malformed #include "
                "(expected: #include \"name\" alone on its line)")
        endif()
        set(name "${CMAKE_MATCH_1}")
        find_include(included "${name}" "${path}" ${line})
        expand(included_text "${included}" "${stack}")

        # The directive's text becomes the content; its newline stays.
        math(EXPR at_length "${at} - ${copied_to}")
        string(SUBSTRING "${text}" ${copied_to} ${at_length} before)
        string(LENGTH "${directive}" directive_length)
        math(EXPR copied_to "${at} + ${directive_length} - 1")
        set(search_from ${copied_to})
        set(result "${result}${before}${included_text}")
    endwhile()

    string(SUBSTRING "${text}" ${copied_to} -1 rest)
    set(${out} "${result}${rest}" PARENT_SCOPE)
endfunction()

# C++ variable for a file, its folder dropped:
# neon/neon-glow-cover.frag -> NEON_GLOW_COVER_FRAG_SRC.
function(variable_for out file)
    get_filename_component(name "${file}" NAME)
    string(TOUPPER "${name}" name)
    string(REGEX REPLACE "[-.]" "_" name "${name}")
    set(${out} "${name}_SRC" PARENT_SCOPE)
endfunction()

# Fails on anything that should not survive into a generated source.
function(check_generated file text)
    string(FIND "${text}" ")shadersrc\"" delimiter)
    if(NOT delimiter EQUAL -1)
        message(FATAL_ERROR "generate-shaders: ${file}: contains the raw string terminator )shadersrc\"")
    endif()
    string(REGEX MATCH "(^|\n)#include[^\n]*" leftover "${text}")
    if(NOT "${leftover}" STREQUAL "")
        string(STRIP "${leftover}" leftover)
        message(FATAL_ERROR "generate-shaders: ${file}: unresolved directive in the output: ${leftover}")
    endif()
    # Nothing substitutes an @NAME@ placeholder. Comment lines are exempt.
    set(rest "${text}")
    while(TRUE)
        string(REGEX MATCH "\n[^\n]*@[A-Z][A-Z0-9_]*@[^\n]*" found "${rest}")
        if("${found}" STREQUAL "")
            break()
        endif()
        if(NOT "${found}" MATCHES "^\n[ \t]*//")
            string(STRIP "${found}" found)
            message(FATAL_ERROR "generate-shaders: ${file}: leftover placeholder: ${found}")
        endif()
        string(FIND "${rest}" "${found}" position)
        string(LENGTH "${found}" found_length)
        math(EXPR next "${position} + ${found_length}")
        string(SUBSTRING "${rest}" ${next} -1 rest)
    endwhile()
endfunction()

set(VARIABLES "")

set(header "#ifndef _EDGE_LIGHTING_SHADERS_H_
#define _EDGE_LIGHTING_SHADERS_H_

// Generated by lib/shaders/generate-shaders.cmake from the programs under
// lib/shaders/ at build time. Do not edit. The programs are listed in
// lib/shaders/shader-list.cmake.
// The GLSL version line is chosen by CMake per platform:
//   macOS  -> #version 330 core
//   Win/Linux -> #version 300 es
// The .frag/.vert files themselves contain no #version directive.
// The .glsl files and the tuning headers are not shaders: each shader names
// the ones it needs with an #include line, and the line is replaced by the
// file's text.

namespace EdgeLighting
{
        namespace ShaderSource
        {
")

# What every program starts with. GLSL ES fetches a sampler2D at lowp unless told
# otherwise, too coarse for the half-float tables; desktop 3.30 has no such
# statement, and ignores precision.
set(prologue "${GLSL_VERSION}\n")
if(GLSL_VERSION MATCHES " es$")
    string(APPEND prologue "precision highp sampler2D;\n")
endif()

foreach(file IN LISTS EDGE_LIGHTING_SHADERS)
    if(NOT EXISTS "${SHADER_DIR}/${file}")
        message(FATAL_ERROR "generate-shaders: ${SHADER_LIST} names ${file}, which is not in ${SHADER_DIR}")
    endif()
    expand(body "${SHADER_DIR}/${file}" "")
    set(source "${prologue}${body}\n")
    check_generated("${file}" "${source}")
    variable_for(variable "${file}")
    if(variable IN_LIST VARIABLES)
        message(FATAL_ERROR "generate-shaders: ${file}: another program is already named ${variable}")
    endif()
    list(APPEND VARIABLES "${variable}")
    string(APPEND header "                static const char *const ${variable} = R\"shadersrc(${source})shadersrc\";\n\n")
endforeach()

string(APPEND header "        }
}

#endif // _EDGE_LIGHTING_SHADERS_H_
")

# Write only on a change, so an edit that changes no output recompiles nothing.
set(write TRUE)
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
    if("${existing}" STREQUAL "${header}")
        set(write FALSE)
    endif()
endif()
if(write)
    file(WRITE "${OUTPUT}" "${header}")
endif()

if(DEFINED DEPFILE)
    get_property(read_files GLOBAL PROPERTY GEN_READ_FILES)
    list(REMOVE_DUPLICATES read_files)
    set(deps "")
    foreach(file IN LISTS read_files)
        string(REPLACE " " "\\ " escaped "${file}")
        string(APPEND deps " ${escaped}")
    endforeach()
    string(REPLACE " " "\\ " escaped_output "${OUTPUT}")
    file(WRITE "${DEPFILE}" "${escaped_output}:${deps}\n")
endif()
