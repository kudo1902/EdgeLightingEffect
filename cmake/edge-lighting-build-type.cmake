# Default build type, for the project being configured and never for a host's:
# the root and lib/ include this only when they are the top-level project.
#
# Without it a bare `cmake -S . -B build` - the command in README.md, and so the
# one everybody actually runs - leaves CMAKE_BUILD_TYPE empty, and an empty build
# type contributes NO optimisation flag at all. Measured against -O3: the
# per-frame config path ran 1.5x slower and the static library was 11.6 MB
# instead of 844 KB.
#
# Only a default. An explicit -DCMAKE_BUILD_TYPE=Debug (or a multi-config
# generator, which drives the choice per-build and leaves this variable empty
# by design) is left exactly as it was found.
include_guard(GLOBAL)

get_property(_isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _isMultiConfig AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type (Debug, Release, RelWithDebInfo, MinSizeRel)" FORCE)
    message(STATUS "EdgeLightingEffect: no CMAKE_BUILD_TYPE set - defaulting to Release")
endif()
if(NOT _isMultiConfig)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()
