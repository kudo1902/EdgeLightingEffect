#ifndef _EDGE_LIGHTING_CAPACITIES_H_
#define _EDGE_LIGHTING_CAPACITIES_H_

// (Not named limits.h: a directory on an include path would shadow <limits.h>.)
// The capacities a host can see: how many lights a rect or the spotlight takes
// before the rest are ignored. They are plain constants, so a host reads them
// without a shader tuning header (those are internal, and the shaders embed
// them as text). lib/src/config/capacities-check.cpp ties each to its tuning macro, so the
// two cannot drift apart.
//
// The names are the macros' (MAX_ARCS, ...), written under push_macro so this
// header compiles in a translation unit that has already seen the tuning
// header, where each name is a macro. In such a unit the macro stays in force
// and the constant is reached as Limits::ARCS.

namespace EdgeLighting
{
    namespace Limits
    {
        /// Arcs a neon rect draws (the shader's ArcBlock array bound).
        constexpr int ARCS = 8;
        /// Segment boosts a neon rect draws (the shader's SegmentBlock bound).
        constexpr int SEGMENT_BOOSTS = 8;
        /// The perimeter gather's sample ceiling (NeonRectConfig::numSamples defaults to it).
        constexpr int NEON_LOOP_SAMPLES = 128;
        /// Lamps the spotlight draws; entries past it are ignored.
        constexpr int SPOT_LAMPS = 8;
        /// Droplet lanes across the band (DropletsConfig::lanes' hard maximum).
        constexpr int DROPLET_LANES = 64;
        /// A lamp's aperture bloom reaches this many bloom radii out (the strip's support).
        constexpr double SPOT_BLOOM_SUPPORT = 8.0;
    } // namespace Limits

#pragma push_macro("MAX_ARCS")
#pragma push_macro("MAX_SEGMENT_BOOSTS")
#pragma push_macro("NEON_MAX_LOOP_SAMPLES")
#pragma push_macro("SPOT_MAX_LAMPS")
#pragma push_macro("SPOT_BLOOM_WINDOW_OUTER")
#undef MAX_ARCS
#undef MAX_SEGMENT_BOOSTS
#undef NEON_MAX_LOOP_SAMPLES
#undef SPOT_MAX_LAMPS
#undef SPOT_BLOOM_WINDOW_OUTER
    constexpr int MAX_ARCS = Limits::ARCS;
    constexpr int MAX_SEGMENT_BOOSTS = Limits::SEGMENT_BOOSTS;
    constexpr int NEON_MAX_LOOP_SAMPLES = Limits::NEON_LOOP_SAMPLES;
    constexpr int SPOT_MAX_LAMPS = Limits::SPOT_LAMPS;
    constexpr double SPOT_BLOOM_WINDOW_OUTER = Limits::SPOT_BLOOM_SUPPORT;
#pragma pop_macro("SPOT_BLOOM_WINDOW_OUTER")
#pragma pop_macro("SPOT_MAX_LAMPS")
#pragma pop_macro("NEON_MAX_LOOP_SAMPLES")
#pragma pop_macro("MAX_SEGMENT_BOOSTS")
#pragma pop_macro("MAX_ARCS")
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CAPACITIES_H_
