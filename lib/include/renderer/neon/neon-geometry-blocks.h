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
        /// CPU mirror of the std140 `SegmentBlock`.
        typedef struct SegmentBlockData
        {
            int32_t count;                          ///< uSegmentCount: how many entries the shaders read.
            float pad[3];                           ///< std140 padding of the int to 16 bytes.
            glm::vec4 segments[MAX_SEGMENT_BOOSTS]; ///< (position, 1 / sigma, boost, own stops) each.
        } SegmentBlockData;

        static_assert(sizeof(SegmentBlockData) == 16 + 16 * MAX_SEGMENT_BOOSTS,
                      "SegmentBlockData must match the shader's std140 layout");

        /// CPU mirror of the std140 `LoopSamplesBlock`, whose vec2 elements have a
        /// 16-byte stride: .xy holds the position.
        typedef struct LoopSamplesBlockData
        {
            glm::vec4 samples[NEON_MAX_LOOP_SAMPLES];
        } LoopSamplesBlockData;

        static_assert(sizeof(LoopSamplesBlockData) == 16 * NEON_MAX_LOOP_SAMPLES,
                      "LoopSamplesBlockData must match the shader's std140 layout");

        /// CPU mirror of the std140 `ArcBlock`.
        typedef struct ArcBlockData
        {
            int32_t count;            ///< uArcCount: how many entries the shaders read.
            float pad[3];             ///< std140 padding of the int to 16 bytes.
            glm::vec4 arcs[MAX_ARCS]; ///< (start, length, intensity, flags) each; see PackArcBlock.
        } ArcBlockData;

        static_assert(sizeof(ArcBlockData) == 16 + 16 * MAX_ARCS,
                      "ArcBlockData must match the shader's std140 layout");

        /// Packs @c uArcs[].w for arc @p i: bit 0 = it has its own colour stops; bits
        /// 1-8 how far another arc abuts its start and bits 9 and up its end, each
        /// quantised to 0..255 (255 = fully abutting).
        ///
        /// An endpoint's abutment slides its feather from inward (free) to outward
        /// (abutting) in the shaders' @c arcCoverContinuous, so arcs that tile the ring
        /// show no notch and a lone arc lights nothing past its own ends. It is 1 where
        /// another arc covers the perimeter just beside the endpoint and falls to 0
        /// over a feather's width of gap; a hard flip would make a growing arc's tip
        /// jump as it touches the next.
        ///
        /// Only the first @p count entries of @p arcs reach the shader, so only they
        /// abut. @p perimeter is the outline's length in px.
        inline float PackArcFlags(const std::vector<Arc> &arcs, int i, int count, float perimeter)
        {
            // Slack for float round trips, as a perimeter fraction.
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
                // The shader skips a dark arc, so it takes over no endpoint.
                if (o.length <= 0.0f || o.intensity <= 0.0f)
                {
                    continue;
                }
                // Where a.start falls within o, measured forward from o.start.
                float rTail = a.start - o.start;
                rTail -= std::floor(rTail);
                // Covered just before a.start: past o's start (two arcs may share a start) and
                // no further than its end.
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
                // Where a's end falls within o. Covered just after it when inside o but not on
                // o's own end.
                float rHead = end - o.start;
                rHead -= std::floor(rHead);
                // An end a float ulp short of o.start wraps to ~1: take it as ~0.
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

        /// The std140 SegmentBlock for @p segments: (position, invSigma, boost,
        /// hasStops) each. The upload and the coverage table's dirty pieces both use
        /// it, so they describe one block.
        inline SegmentBlockData PackSegmentBlock(const std::vector<SegmentBoost> &segments)
        {
            SegmentBlockData block = {};
            const int count = std::min(static_cast<int>(segments.size()), int(MAX_SEGMENT_BOOSTS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const SegmentBoost &seg = segments[i];
                const float invSigma = 1.0f / std::max(seg.length * 0.5f, 1e-3f);
                // Set, the shader reads row i of the segment atlas; else the base gradient.
                const float hasStops = seg.colorStops.empty() ? 0.0f : 1.0f;
                block.segments[i] = glm::vec4(seg.position, invSigma, seg.boost, hasStops);
            }
            return block;
        }

        /// The std140 ArcBlock for @p arcs: (start, length, intensity,
        /// @ref PackArcFlags) each. Shared as PackSegmentBlock is.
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
