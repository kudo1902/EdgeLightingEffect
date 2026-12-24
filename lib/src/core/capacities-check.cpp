// Ties the public capacities in core/capacities.h to the tuning macros the shaders
// embed. The macros stay the shaders' source of truth (their text is part of
// the generated shader strings); this unit fails to compile if a host-visible
// constant stops matching one.
#include "core/capacities.h"

#include "renderer/neon/neon-tuning.h"
#include "renderer/spotlight/spotlight-tuning.h"

namespace EdgeLighting
{
    static_assert(Limits::ARCS == MAX_ARCS, "core/capacities.h ARCS must equal neon-tuning.h MAX_ARCS");
    static_assert(Limits::SEGMENT_BOOSTS == MAX_SEGMENT_BOOSTS,
                  "core/capacities.h SEGMENT_BOOSTS must equal neon-tuning.h MAX_SEGMENT_BOOSTS");
    static_assert(Limits::NEON_LOOP_SAMPLES == NEON_MAX_LOOP_SAMPLES,
                  "core/capacities.h NEON_LOOP_SAMPLES must equal neon-tuning.h NEON_MAX_LOOP_SAMPLES");
    static_assert(Limits::SPOT_LAMPS == SPOT_MAX_LAMPS,
                  "core/capacities.h SPOT_LAMPS must equal spotlight-tuning.h SPOT_MAX_LAMPS");
    static_assert(Limits::SPOT_BLOOM_SUPPORT == SPOT_BLOOM_WINDOW_OUTER,
                  "core/capacities.h SPOT_BLOOM_SUPPORT must equal spotlight-tuning.h's");
} // namespace EdgeLighting
