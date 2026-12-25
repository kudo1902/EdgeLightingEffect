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
        /// Which pieces' ARC channels (.r / .g) of the glow coverage table moved
        /// between the arc blocks @p oldArcs and @p newArcs, for a config whose
        /// shape, winding and glow radius did not change (those move every
        /// piece, and the caller says so itself). The segments' channels are
        /// @ref GetGlowCoverDirtySegmentPieces's: a piece's arc channels depend
        /// on the arcs alone, its segment channels on the segments alone, so
        /// each kind is re-baked only where it moved.
        ///
        /// Exact because every texel of neon-glow-cover.frag integrates the
        /// arcs' and segments' coverage over ITS OWN piece and nothing else:
        /// pieceCover clips each arc's trapezoid and each segment's bell to
        /// [0, len] of the piece, and normalises by the kernel's mass over the
        /// same span. So a light whose support misses a piece leaves that
        /// piece's texels exactly as they were, and a changed light dirties
        /// the pieces its old support and its new support meet. Compared as
        /// PACKED, so a neighbour's move that changes an arc's abut flags -
        /// and with them its trapezoid - counts as a change to that arc.
        ///
        /// What reaches every piece instead, and so dirties all of them:
        ///   - the brightest arc's intensity, which arcsOnPiece clamps every
        ///     piece's coverage to (`most`, over arcs with intensity above 0
        ///     and length above 1e-6 - the same test, so an arc crossing either
        ///     threshold moves it too);
        ///   - an arc over the whole ring (length >= 1 - 1e-6), which lights
        ///     every piece without a trapezoid;
        ///   - a segment whose bell reaches round the whole ring (the bake's
        ///     reach, min(GLOW_COVER_BELL_REACH / invSigma, 0.5), at its cap
        ///     of 0.5).
        /// The supports are the bake's own: an arc's trapezoid lies inside
        /// [start - tail feather, start + length + head feather], a segment's
        /// bell is cut at position +/- reach. An arc that only MOVED - its
        /// intensity and abut flags the same - dirties less than its two
        /// supports: only the bands its ends swept (see arcMoved below).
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
            // An arc whose ends moved but whose intensity and abut flags did
            // not: its trapezoid is a ramp at each end and a plateau between,
            // so its coverage changed only where an end's ramp was or is - from
            // the old end to the new, the short way, plus the feather each
            // side. Not elsewhere, provided the arc never shrinks through 0 or
            // grows through the whole ring on the way, which `wrapped` checks.
            // So a wipe re-bakes round its head, a travelling arc round both
            // ends, rather than every piece either support meets.
            //
            // "Moved" is BITWISE, since the table is compared - and has to stay -
            // texel for texel with a full bake: an end moved if the float the
            // bake computes it as changed (arc.x for the tail, arc.x + arc.y for
            // the head, which a start wrapping past 0 changes by a whole lap
            // with the head where it was), or if its ramp's width did (the bake
            // caps each feather at ARC_FEATHER_MAX_SHARE of the length, computed
            // here as arcsOnPiece computes it). And when ONE end moved, the
            // pieces holding the other end's ramp that lie half a perimeter on
            // from the moved band are dirtied too: arcsOnPiece shifts each
            // arc's image by k = floor(lo + 0.5), lo measured from one end, so
            // an end passing a piece's antipode sends that piece's other ramp
            // down another float path to the same value. (A piece wholly on the
            // plateau or off the arc clips to the same span or to nothing
            // whatever k is.) Measured: without both rules 1 table in 795
            // random edits differed from a full bake by a half-float step.
            //
            // Never more than the two supports: those are exact too, and for a
            // short arc they are the smaller set.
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

        /// Which pieces' SEGMENT channels (.b / .a) of the glow coverage table
        /// moved between the segment blocks @p oldSegments and @p newSegments -
        /// the segment half of @ref GetGlowCoverDirtyArcPieces, under the same
        /// conditions and for the same reasons: a changed segment dirties the
        /// pieces its old and new bells reach, cut where the bake cuts them.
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
