#ifndef _NEON_GEOMETRY_BLOCKS_H_
#define _NEON_GEOMETRY_BLOCKS_H_

// The CPU mirrors of the neon's std140 light blocks (SegmentBlock,
// LoopSamplesBlock, ArcBlock) and the functions that pack them, the arcs'
// abutment flags included. The layout must match the GLSL to the byte, which
// the static_asserts below pin.

#include "renderer/neon/neon-geometry-base.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        /// CPU-side mirror of neon.frag's std140 `SegmentBlock`: the int is
        /// padded to 16 bytes and each vec3 element to a vec4 stride.
        typedef struct SegmentBlockData
        {
            int32_t count;                          ///< uSegmentCount: how many entries the shaders read.
            float pad[3];                           ///< std140 padding of the int to 16 bytes.
            glm::vec4 segments[MAX_SEGMENT_BOOSTS]; ///< (position, 1 / sigma, boost, own stops) each.
        } SegmentBlockData;

        static_assert(sizeof(SegmentBlockData) == 16 + 16 * MAX_SEGMENT_BOOSTS,
                      "SegmentBlockData must match the shader's std140 layout");

        /// CPU-side mirror of neon.frag's std140 `LoopSamplesBlock`. std140
        /// pads each vec2 to a 16-byte stride, so we store as vec4 and the
        /// shader reads .xy. Sized by NEON_MAX_LOOP_SAMPLES (neon-tuning.h),
        /// which also sizes the shader's uLoopSamples array.
        typedef struct LoopSamplesBlockData
        {
            glm::vec4 samples[NEON_MAX_LOOP_SAMPLES];
        } LoopSamplesBlockData;

        static_assert(sizeof(LoopSamplesBlockData) == 16 * NEON_MAX_LOOP_SAMPLES,
                      "LoopSamplesBlockData must match the shader's std140 layout");

        /// CPU-side mirror of neon.frag's std140 `ArcBlock`. Same layout
        /// pattern as SegmentBlockData: int padded to 16 bytes, then a vec4
        /// per array element (start, length, intensity, flags) - the flags
        /// being PackArcFlags' bitmask: own colour stops, and whether another
        /// arc abuts the start or the end.
        typedef struct ArcBlockData
        {
            int32_t count;            ///< uArcCount: how many entries the shaders read.
            float pad[3];             ///< std140 padding of the int to 16 bytes.
            glm::vec4 arcs[MAX_ARCS]; ///< (start, length, intensity, flags) each; see PackArcBlock.
        } ArcBlockData;

        static_assert(sizeof(ArcBlockData) == 16 + 16 * MAX_ARCS,
                      "ArcBlockData must match the shader's std140 layout");

        /// Packs @c uArcs[].w for arc @p i: bit 0 = the arc has its own colour
        /// stops; bits 1-8 (value 2 * q) = how far another arc abuts its START,
        /// bits 9+ (value 512 * q) = how far another arc abuts its END, each
        /// quantised to q in 0..255 (255 = fully abutting, 0 = free).
        ///
        /// The abutment amount chooses each endpoint's feather direction in the
        /// shaders' @c arcCoverContinuous (0 = ramp inward, 1 = ramp outward,
        /// in between the ramp slides), and getting that per-endpoint is what
        /// lets two arcs tile the ring without a seam notch while a lone arc
        /// still lights nothing outside its own span. Both properties matter:
        /// see the long note in neon.frag, and in particular why a symmetric
        /// feather cannot satisfy both at @c cornerRadius 0.
        ///
        /// The amount is 1 where another arc covers the perimeter immediately
        /// beside the endpoint and falls linearly to 0 over the endpoint's
        /// feather width of open gap. A hard on/off flip made the tip of a
        /// growing arc jump by its whole feather (and light the dark gap
        /// between the two ramps at once) the frame two arcs touched.
        ///
        /// It is a pure function of the arc set, so it is resolved here, once
        /// per frame, rather than by an O(arcs^2) scan in every fragment.
        ///
        /// @p arcs is the list as packed - only the first @p count entries are
        /// visible to the shader, so only they can abut. @p perimeter is the
        /// outline's length in px, to turn the feather widths into fractions.
        inline float PackArcFlags(const std::vector<Arc> &arcs, int i, int count, float perimeter)
        {
            // Perimeter-fraction slop. Endpoints that are meant to coincide are
            // usually authored as exact values or driven by an animation, so
            // this only has to absorb float round-trip error.
            constexpr float EPS = 1e-5f;
            const float tailReach = std::max(static_cast<float>(TAIL_FEATHER_PX) / std::max(perimeter, 1e-3f), EPS);
            const float headReach = std::max(static_cast<float>(HEAD_FEATHER_PX) / std::max(perimeter, 1e-3f), EPS);
            const Arc &a = arcs[i];
            float flags = a.colorStops.empty() ? 0.0f : 1.0f;

            float end = a.start + a.length;
            float tailAmount = 0.0f;
            float headAmount = 0.0f;
            for (int b = 0; b < count; ++b)
            {
                if (b == i)
                {
                    continue;
                }
                const Arc &o = arcs[b];
                // A dark arc is skipped by the shader's coverage loop, so it
                // cannot take over a neighbour's endpoint either.
                if (o.length <= 0.0f || o.intensity <= 0.0f)
                {
                    continue;
                }
                // Where a.start falls within o, measured forward from o.start.
                float rTail = a.start - o.start;
                rTail -= std::floor(rTail);
                // Covers strictly BEFORE a.start: rTail must be past o's start
                // (rTail > 0 excludes two arcs that merely share a start point)
                // and no further than its end.
                if (rTail > EPS && rTail <= o.length + EPS)
                {
                    tailAmount = 1.0f;
                }
                else
                {
                    // Open gap from o's end forward to a.start.
                    float gap = rTail - o.length;
                    gap -= std::floor(gap);
                    tailAmount = std::max(tailAmount, 1.0f - gap / tailReach);
                }
                // Where a's end falls within o. Covers strictly AFTER it when
                // the end lands inside o but not exactly on o's own end - an
                // arc finishing where this one finishes extends nothing.
                float rHead = end - o.start;
                rHead -= std::floor(rHead);
                // An end a float ulp short of o.start wraps to ~1; it is
                // meant to coincide with o.start, so take it as ~0.
                if (rHead > 1.0f - EPS)
                {
                    rHead -= 1.0f;
                }
                if (rHead < o.length - EPS)
                {
                    headAmount = 1.0f;
                }
                else
                {
                    // Open gap from a's end forward to o.start.
                    headAmount = std::max(headAmount, 1.0f - (1.0f - rHead) / headReach);
                }
            }
            const float qTail = std::round(std::min(std::max(tailAmount, 0.0f), 1.0f) * 255.0f);
            const float qHead = std::round(std::min(std::max(headAmount, 0.0f), 1.0f) * 255.0f);
            flags += 2.0f * qTail + 512.0f * qHead;
            return flags;
        }

        /// The std140 SegmentBlock for @p segments (a rect's
        /// segmentBoosts), as neon.frag, neon-emission.frag and neon-glow-cover.frag
        /// read it: vec4(position, invSigma, boost, hasStops), capped at the
        /// block's size. One packer for the upload and for the glow coverage
        /// table's dirty pieces, so the two cannot describe different blocks.
        inline SegmentBlockData PackSegmentBlock(const std::vector<SegmentBoost> &segments)
        {
            SegmentBlockData block = {};
            const int count = std::min(static_cast<int>(segments.size()), int(MAX_SEGMENT_BOOSTS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const SegmentBoost &seg = segments[i];
                const float invSigma = 1.0f / std::max(seg.length * 0.5f, 1e-3f);
                // .w = hasOwnStops flag; the shader reads its colour from row
                // `i` of the segment LUT atlas when set, else falls back to the
                // base gradient at that sample.
                const float hasStops = seg.colorStops.empty() ? 0.0f : 1.0f;
                block.segments[i] = glm::vec4(seg.position, invSigma, seg.boost, hasStops);
            }
            return block;
        }

        /// The std140 ArcBlock for @p arcs: vec4(start, length, intensity,
        /// flags) - .w the PackArcFlags bitmask, not just hasStops - capped at
        /// the block's size. Shared for the reason PackSegmentBlock is.
        inline ArcBlockData PackArcBlock(const std::vector<Arc> &arcs, float perimeter)
        {
            ArcBlockData block = {};
            const int count = std::min(static_cast<int>(arcs.size()), int(MAX_ARCS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const Arc &arc = arcs[i];
                block.arcs[i] = glm::vec4(arc.start, arc.length, arc.intensity, PackArcFlags(arcs, i, count, perimeter));
            }
            return block;
        }
    }
}

#endif // _NEON_GEOMETRY_BLOCKS_H_
