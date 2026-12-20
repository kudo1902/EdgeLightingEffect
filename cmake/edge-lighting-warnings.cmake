# Warning flags for first-party targets (I129).
#
# Every target this project owns calls edge_lighting_set_warnings(target): the
# library, the C ABI, the demos, the tools and the tests. Third-party code
# (external/, ImGui, glad, googletest, stb) never does, so its warnings are not
# ours to fix. The tree builds clean at -Wall -Wextra in Release and Debug;
# EDGE_LIGHTING_WERROR keeps it that way (off by default, so a newer compiler's
# new warning never breaks a host's configure).
include_guard(GLOBAL)

option(EDGE_LIGHTING_WERROR "Treat warnings in first-party targets as errors" OFF)

function(edge_lighting_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(EDGE_LIGHTING_WERROR)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
        if(EDGE_LIGHTING_WERROR)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()
