# The library inside another project (the only supported way to use it). Run as
#
#   cmake -DREPO_DIR=... -DWORK_DIR=... -DGENERATOR=... -DCXX_COMPILER=...
#         -DC_COMPILER=... -DMODE=lib|root|standalone -P host-project-test.cmake
#
#   lib         the host adds lib/, builds and runs. The build directory is kept,
#               so only the first run compiles the library.
#   root        the host adds the repository root: configures, with no demo, no
#               changed build type and no clash with the host's own glad target.
#   standalone  lib/ configured alone defaults to Release, as the root does.
cmake_minimum_required(VERSION 3.15)

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        string(REPLACE ";" " " command "${ARGN}")
        message(FATAL_ERROR "failed (${result}): ${command}\n${output}")
    endif()
endfunction()

set(work "${WORK_DIR}/${MODE}")
set(common
    -B "${work}" -G "${GENERATOR}"
    "-DCMAKE_C_COMPILER=${C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
set(host -S "${REPO_DIR}/tests/host-project" ${common}
    "-DHOST_GLAD_DIR=${REPO_DIR}/external" -DEDGE_LIGHTING_LOG_LEVEL=WARN)

if(MODE STREQUAL "lib")
    run("${CMAKE_COMMAND}" ${host} "-DEDGE_LIGHTING_DIR=${REPO_DIR}/lib")
    run("${CMAKE_COMMAND}" --build "${work}" --target host --parallel 4)
    find_program(host_binary NAMES host PATHS "${work}" "${work}/Debug" NO_DEFAULT_PATH)
    if(NOT host_binary)
        message(FATAL_ERROR "the host's binary is not in ${work}")
    endif()
    run("${host_binary}")
elseif(MODE STREQUAL "root")
    file(REMOVE_RECURSE "${work}")
    run("${CMAKE_COMMAND}" ${host} "-DEDGE_LIGHTING_DIR=${REPO_DIR}")
elseif(MODE STREQUAL "standalone")
    file(REMOVE_RECURSE "${work}")
    run("${CMAKE_COMMAND}" -S "${REPO_DIR}/lib" ${common})
    load_cache("${work}" READ_WITH_PREFIX cached_ CMAKE_BUILD_TYPE CMAKE_CONFIGURATION_TYPES)
    if(NOT cached_CMAKE_CONFIGURATION_TYPES AND NOT cached_CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "lib/ alone configured with CMAKE_BUILD_TYPE '${cached_CMAKE_BUILD_TYPE}', not Release")
    endif()
else()
    message(FATAL_ERROR "MODE must be lib, root or standalone, not '${MODE}'")
endif()
