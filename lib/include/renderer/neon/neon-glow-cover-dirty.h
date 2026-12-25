#ifndef _NEON_GLOW_COVER_DIRTY_H_
#define _NEON_GLOW_COVER_DIRTY_H_

// Which pieces of the coverage table a light change dirties: one bit per piece,
// arcs and segments in separate masks, from the old and new packed blocks. The
// supports are the bake's own (an arc's feathered trapezoid, a segment's bell
// cut at GLOW_COVER_BELL_REACH): change how the bake places a light and these
// must follow, or the table stops matching a full bake.

#include "renderer/neon/neon-glow-cover-pieces.h"
#include <bitset>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        /// Which pieces' arc channels (.r / .g) of the glow coverage table moved
        /// between the packed blocks @p oldArcs and @p newArcs, for a config whose
        /// shape, winding and glow radius did not change (those move every piece).
        ///
        /// Exact, because each texel of neon-glow-cover.frag integrates the lights over
        /// its own piece alone: a changed arc dirties only the pieces its old and new
        /// supports meet, [start - tail feather, start + length + head feather].
        /// Compared as packed, so a neighbour that changes an arc's abut flags counts.
        /// Every piece is dirty when the brightest arc's intensity moves (the bake
        /// clamps every piece to it) or an arc covers the whole ring.
        inline uint32_t GetGlowCoverDirtyArcPieces(const ArcBlockData &oldArcs, const ArcBlockData &newArcs,
                                                   const InstanceConfig &config)
        {
            const std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> spans = GetGlowCoverPieceSpans(config);
            const float perimeter = std::max(GetPerimeter(config), 1e-3f);
            const float tailFeather = static_cast<float>(TAIL_FEATHER_PX) / perimeter;
            const float headFeather = static_cast<float>(HEAD_FEATHER_PX) / perimeter;

            auto lights = [](const glm::vec4 &arc)
            { return arc.z > 0.0f && arc.y > 1e-6f; };
            auto brightest = [&](const ArcBlockData &block)
            {
                float most = 0.0f;
                for (int i = 0; i < block.count; ++i)
                {
                    if (lights(block.arcs[i]))
                    {
                        most = std::max(most, block.arcs[i].z);
                    }
                }
                return most;
            };
            if (brightest(oldArcs) != brightest(newArcs))
            {
                return GLOW_COVER_ALL_PIECES;
            }

            uint32_t mask = 0;
            auto arcSupport = [&](const glm::vec4 &arc) -> uint32_t
            {
                if (!lights(arc))
                {
                    return 0u;
                }
                if (arc.y >= 1.0f - 1e-6f)
                {
                    return GLOW_COVER_ALL_PIECES;
                }
                return GetGlowCoverPiecesTouching(spans, arc.x - tailFeather, arc.x + arc.y + headFeather);
            };
            // An arc that only moved (intensity and abut flags the same) changed coverage
            // only where an end's ramp was or is: from the old end to the new, the short
            // way, plus the feather each side. `wrapped` rules out an arc that shrank
            // through 0 or grew past the ring on the way.
            //
            // "Moved" is bitwise, on the floats the bake computes, since the table must
            // equal a full bake texel for texel. When one end moved, the pieces holding
            // the other end's ramp half a perimeter on from it are dirty too: the bake
            // shifts an arc's image by k = floor(lo + 0.5) measured from one end, so that
            // ramp takes another float path there. See docs/design/tuning-notes.md,
            // "Neon geometry". Never more than the two supports, which are exact too.
            auto feather = [](float full, const glm::vec4 &arc)
            {
                return std::min(full, arc.y * static_cast<float>(ARC_FEATHER_MAX_SHARE));
            };
            auto near = [&](float from, float to, float width) -> uint32_t
            {
                return GetGlowCoverPiecesTouching(spans, std::min(from, to) - width, std::max(from, to) + width);
            };
            auto far = [&](float from, float to, float width) -> uint32_t
            {
                return GetGlowCoverPiecesTouching(spans, std::min(from, to) - width + 0.5f,
                                                  std::max(from, to) + width + 0.5f);
            };
            auto pieces = [](uint32_t mask)
            { return std::bitset<GLOW_COVER_PIECES>(mask).count(); };
            auto arcMoved = [&](const glm::vec4 &before, const glm::vec4 &after) -> uint32_t
            {
                const bool partial = lights(before) && lights(after) && before.y < 1.0f - 1e-6f &&
                                     after.y < 1.0f - 1e-6f;
                if (!partial || before.z != after.z || before.w != after.w)
                {
                    return arcSupport(before) | arcSupport(after);
                }
                float dStart = after.x - before.x;
                dStart -= std::round(dStart);
                float dEnd = (after.x + after.y) - (before.x + before.y);
                dEnd -= std::round(dEnd);
                const bool wrapped = std::abs(before.y + dEnd - dStart - after.y) > 1e-4f;
                if (wrapped)
                {
                    return arcSupport(before) | arcSupport(after);
                }
                const float s = before.x;
                const float e = before.x + before.y;
                const bool tailMoved =
                    s != after.x || feather(tailFeather, before) != feather(tailFeather, after);
                const bool headMoved =
                    e != after.x + after.y || feather(headFeather, before) != feather(headFeather, after);
                uint32_t moved = 0;
                if (tailMoved)
                {
                    moved |= near(s, s + dStart, tailFeather);
                }
                if (headMoved)
                {
                    moved |= near(e, e + dEnd, headFeather);
                }
                if (tailMoved && !headMoved)
                {
                    moved |= far(s, s + dStart, tailFeather) & near(e, e, headFeather);
                }
                if (headMoved && !tailMoved)
                {
                    moved |= far(e, e + dEnd, headFeather) & near(s, s, tailFeather);
                }
                const uint32_t supports = arcSupport(before) | arcSupport(after);
                return (pieces(moved) < pieces(supports)) ? moved : supports;
            };
            const int arcCount = std::max(oldArcs.count, newArcs.count);
            for (int i = 0; i < arcCount; ++i)
            {
                const glm::vec4 none(0.0f);
                const glm::vec4 &before = (i < oldArcs.count) ? oldArcs.arcs[i] : none;
                const glm::vec4 &after = (i < newArcs.count) ? newArcs.arcs[i] : none;
                if (before != after)
                {
                    mask |= arcMoved(before, after);
                }
            }
            return mask;
        }

        /// The same for the segments: which pieces' segment channels (.b / .a) moved. A
        /// changed segment dirties the pieces its old and
        /// new bells reach, cut at GLOW_COVER_BELL_REACH as the bake cuts them; one that
        /// reaches round the ring dirties all.
        inline uint32_t GetGlowCoverDirtySegmentPieces(const SegmentBlockData &oldSegments,
                                                       const SegmentBlockData &newSegments, const InstanceConfig &config)
        {
            const std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> spans = GetGlowCoverPieceSpans(config);
            uint32_t mask = 0;
            auto segmentSupport = [&](const glm::vec4 &seg) -> uint32_t
            {
                if (seg.z <= 0.0f)
                {
                    return 0u;
                }
                if (seg.y <= 1e-6f)
                {
                    return GLOW_COVER_ALL_PIECES;
                }
                const float reach = std::min(static_cast<float>(GLOW_COVER_BELL_REACH) / seg.y, 0.5f);
                if (reach >= 0.5f)
                {
                    return GLOW_COVER_ALL_PIECES;
                }
                return GetGlowCoverPiecesTouching(spans, seg.x - reach, seg.x + reach);
            };
            const int segmentCount = std::max(oldSegments.count, newSegments.count);
            for (int i = 0; i < segmentCount; ++i)
            {
                const glm::vec4 none(0.0f);
                const glm::vec4 &before = (i < oldSegments.count) ? oldSegments.segments[i] : none;
                const glm::vec4 &after = (i < newSegments.count) ? newSegments.segments[i] : none;
                if (before != after)
                {
                    mask |= segmentSupport(before) | segmentSupport(after);
                }
            }
            return mask;
        }
    }
}

#endif // _NEON_GLOW_COVER_DIRTY_H_
