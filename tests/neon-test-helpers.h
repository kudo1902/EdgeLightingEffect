#ifndef _NEON_TEST_HELPERS_H_
#define _NEON_TEST_HELPERS_H_

// Small builders shared by the neon geometry and glow cover layout tests. CPU
// only: nothing here touches GL.

#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-geometry-regions.h"

#include <vector>

namespace NeonTest
{
    using namespace EdgeLighting;

    /// An InstanceConfig for a rect of @p width x @p height with corner radius
    /// @p radius at resolution scale @p scale. Everything else is the default.
    inline InstanceConfig MakeConfig(float width, float height, float radius = 0.0f, float scale = 0.5f)
    {
        InstanceConfig config;
        config.geometry.width = width;
        config.geometry.height = height;
        config.geometry.cornerRadius = radius;
        config.neon.resolutionScale = scale;
        return config;
    }

    /// An arc over [start, start + length) of the given intensity.
    inline Arc MakeArc(float start, float length, float intensity = 1.0f)
    {
        Arc arc;
        arc.start = start;
        arc.length = length;
        arc.intensity = intensity;
        return arc;
    }

    /// A segment boost centred at @p position, @p length wide.
    inline SegmentBoost MakeSegment(float position, float length, float boost = 1.0f)
    {
        SegmentBoost seg;
        seg.position = position;
        seg.length = length;
        seg.boost = boost;
        return seg;
    }
}

#endif // _NEON_TEST_HELPERS_H_
