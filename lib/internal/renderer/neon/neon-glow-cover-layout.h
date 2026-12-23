#ifndef _NEON_GLOW_COVER_LAYOUT_H_
#define _NEON_GLOW_COVER_LAYOUT_H_

// The glow coverage table's layout, piece spans and dirty-piece masks, lifted
// out of neon-instance.cpp. Pure CPU code, no GL calls.

#include "renderer/neon/neon-geometry.h"

#include <bitset>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        static_assert(GLOW_COVER_MIN_WIDTH - 2 - 2 * GLOW_COVER_OVERHANG - 2 * GLOW_COVER_CORNER_OVERHANG >=
                          2 * GLOW_COVER_MIN_INTERIOR,
                      "the narrowest glow coverage table must leave columns for both pieces of a band");

        static_assert(GLOW_COVER_MIN_WIDTH % GLOW_COVER_WIDTH_STEP == 0 &&
                          GLOW_COVER_MAX_WIDTH % GLOW_COVER_WIDTH_STEP == 0,
                      "the glow coverage table's width bounds are whole steps");

        /// The glow coverage table's layout at @p width columns, with the
        /// tuning header's overhangs. @p width is clamped to
        /// [GLOW_COVER_MIN_WIDTH, GLOW_COVER_MAX_WIDTH], which the
        /// static_assert above guarantees leaves both pieces of a band their
        /// GLOW_COVER_MIN_INTERIOR.
        inline GlowCoverLayout MakeGlowCoverLayout(int width)
        {
            GlowCoverLayout layout;
            layout.width = std::clamp(width, int(GLOW_COVER_MIN_WIDTH), int(GLOW_COVER_MAX_WIDTH));
            layout.overhang = GLOW_COVER_OVERHANG;
            layout.cornerOverhang = GLOW_COVER_CORNER_OVERHANG;
            layout.minInterior = GLOW_COVER_MIN_INTERIOR;
            return layout;
        }

        /// The columns the glow coverage table wants for @p config: the
        /// longest band's interior at one column per S full-res px, S set by
        /// the halo width, plus the overhangs, in whole WIDTH_STEPs between
        /// MIN_WIDTH and MAX_WIDTH - see the formula beside
        /// GLOW_COVER_PX_PER_COLUMN_PER_KH in neon-tuning.h.
        ///
        /// A function of the width, height, corner radius and glow radius
        /// only - all four in OnConfigChanged's glowCoverShapeDirty - so a new
        /// width always comes with a full re-bake, and costs the reallocation
        /// and nothing more. A narrow glow on a large rect still gets the
        /// whole MAX_WIDTH: the table's overhangs resolve distance past a
        /// piece's end in halo widths, and V21 sized the width for exactly
        /// that case (768 columns read 6 levels off a 1 px halo on a 4K rect).
        inline int GetGlowCoverWidth(const InstanceConfig &config)
        {
            const float r = GetDrawnCornerRadius(config);
            const float straight = std::max(std::max(config.geometry.width, config.geometry.height) - 2.0f * r, 0.0f);
            const float longest = straight + glm::half_pi<float>() * r;
            const float kh = std::max(config.neon.glowRadius, static_cast<float>(EMISSION_MIN_WIDTH));
            const float spacing = std::clamp(static_cast<float>(GLOW_COVER_PX_PER_COLUMN_PER_KH) * kh,
                                             static_cast<float>(GLOW_COVER_MIN_PX_PER_COLUMN),
                                             static_cast<float>(GLOW_COVER_MAX_PX_PER_COLUMN));
            // In float until the clamp: a degenerate rect's L / S must not
            // overflow an int on its way to MAX_WIDTH.
            const float need = 2.0f + 2.0f * GLOW_COVER_OVERHANG + 2.0f * GLOW_COVER_CORNER_OVERHANG +
                               std::ceil(longest / spacing);
            const float step = static_cast<float>(GLOW_COVER_WIDTH_STEP);
            const float width = std::ceil(need / step) * step;
            return static_cast<int>(std::clamp(width, static_cast<float>(GLOW_COVER_MIN_WIDTH),
                                               static_cast<float>(GLOW_COVER_MAX_WIDTH)));
        }

        static_assert(GLOW_COVER_SEG_MIN_WIDTH - 2 - 2 * GLOW_COVER_SEG_OVERHANG - 2 * GLOW_COVER_SEG_CORNER_OVERHANG >=
                          2 * GLOW_COVER_MIN_INTERIOR,
                      "the narrowest segment table must leave columns for both pieces of a band");

        static_assert(GLOW_COVER_SEG_MIN_WIDTH % GLOW_COVER_WIDTH_STEP == 0,
                      "the segment table's width floor is a whole step");

        /// The segment table's layout at @p width columns: MakeGlowCoverLayout
        /// with the segment overhangs, clamped to [GLOW_COVER_SEG_MIN_WIDTH,
        /// GLOW_COVER_MAX_WIDTH].
        inline GlowCoverLayout MakeGlowCoverSegmentLayout(int width)
        {
            GlowCoverLayout layout;
            layout.width = std::clamp(width, int(GLOW_COVER_SEG_MIN_WIDTH), int(GLOW_COVER_MAX_WIDTH));
            layout.overhang = GLOW_COVER_SEG_OVERHANG;
            layout.cornerOverhang = GLOW_COVER_SEG_CORNER_OVERHANG;
            layout.minInterior = GLOW_COVER_MIN_INTERIOR;
            return layout;
        }

        /// The columns the segment table wants for @p block, the segment block
        /// the bake reads: the longest band at one column per
        /// 1 / GLOW_COVER_SEG_COLUMNS_PER_SIGMA of the narrowest lit bell's
        /// standard deviation, plus the segment overhangs, in whole
        /// WIDTH_STEPs from GLOW_COVER_SEG_MIN_WIDTH up to @p mainWidth - see
        /// neon-tuning.h. The bell is the bake's own: exp(-(d invSigma)^2),
        /// so its standard deviation is 1 / (sqrt(2) invSigma) of the
        /// perimeter, read from the PACKED block (.y) so the two cannot
        /// disagree. A lit segment with invSigma at 0 lights the whole ring
        /// uniformly (the bake's own branch) and sets no width.
        /// @return GLOW_COVER_SEG_MIN_WIDTH when no segment sets a width.
        inline int GetGlowCoverSegmentWidth(const SegmentBlockData &block, const InstanceConfig &config, int mainWidth)
        {
            float sigma = 0.0f;
            for (int i = 0; i < block.count; ++i)
            {
                const glm::vec4 &seg = block.segments[i];
                if (seg.z <= 0.0f || seg.y <= 1e-6f)
                {
                    continue;
                }
                const float s = 0.7071067811865476f / seg.y;
                sigma = (sigma > 0.0f) ? std::min(sigma, s) : s;
            }
            if (sigma <= 0.0f)
            {
                return GLOW_COVER_SEG_MIN_WIDTH;
            }
            const float r = GetDrawnCornerRadius(config);
            const float straight = std::max(std::max(config.geometry.width, config.geometry.height) - 2.0f * r, 0.0f);
            const float longest = straight + glm::half_pi<float>() * r;
            const float spacing = sigma * std::max(GetPerimeter(config), 1e-3f) /
                                  static_cast<float>(GLOW_COVER_SEG_COLUMNS_PER_SIGMA);
            const float need = 2.0f + 2.0f * GLOW_COVER_SEG_OVERHANG + 2.0f * GLOW_COVER_SEG_CORNER_OVERHANG +
                               std::ceil(longest / std::max(spacing, 1e-3f));
            const float step = static_cast<float>(GLOW_COVER_WIDTH_STEP);
            const float width = std::ceil(need / step) * step;
            return static_cast<int>(std::clamp(width, static_cast<float>(GLOW_COVER_SEG_MIN_WIDTH),
                                               static_cast<float>(std::max(mainWidth, int(GLOW_COVER_SEG_MIN_WIDTH)))));
        }

        /// How many of each band's @p layout Shared() columns go to its
        /// straight, the rest going to its corner (neon-pieces.glsl,
        /// glowCoverInner): .x for the two vertical straights' bands, .y for
        /// the two horizontal ones'. In proportion to the straight's and the
        /// quarter arc's lengths, so every piece gets columns in proportion to
        /// its length - a circle's corners take what its straights do not
        /// need - and each keeps the layout's minInterior. Whole columns, and
        /// computed HERE once for the bake and every neon.frag program alike:
        /// the two shaders work in different units, and a split each rounded
        /// for itself could land a column apart and read the whole band from
        /// the wrong texels. A function of the geometry and the layout alone;
        /// the bake stores it with the table (GlowCoverTable::split), and the
        /// reads take it from there.
        inline glm::vec2 GetGlowCoverSplit(const InstanceConfig &config, const GlowCoverLayout &layout)
        {
            const float r = GetDrawnCornerRadius(config);
            const float arc = glm::half_pi<float>() * r;
            const float shared = float(layout.Shared());
            const float minInner = float(layout.minInterior);
            auto split = [&](float straight)
            {
                const float total = straight + arc;
                const float inner = (total > 0.0f) ? std::round(shared * straight / total) : std::round(shared * 0.5f);
                return std::clamp(inner, minInner, shared - minInner);
            };
            return glm::vec2(split(std::max(config.geometry.height - 2.0f * r, 0.0f)),
                             split(std::max(config.geometry.width - 2.0f * r, 0.0f)));
        }

        /// The glow coverage table's eight pieces, numbered as its bands hold
        /// them: piece 2b is band b's straight, piece 2b + 1 its corner. One
        /// bit each in NeonRectState::mGlowCover's two dirty masks.
        inline constexpr int GLOW_COVER_PIECES = 8;

        inline constexpr uint32_t GLOW_COVER_ALL_PIECES = (1u << GLOW_COVER_PIECES) - 1u; ///< The mask with every piece dirty.
        static_assert(GLOW_COVER_ALL_PIECES == 0xFFu,
                      "NeonRectState::mGlowCover's dirty masks start at 0xFF: every piece, which is this");

        /// Where one piece lies on the perimeter, in the same [0, 1) parameter
        /// the arcs and segments are placed in: it runs from @c start for
        /// @c length in the direction @c sign.
        typedef struct GlowCoverPieceSpan
        {
            float start;  ///< Where the piece begins, perimeter fraction in [0, 1).
            float sign;   ///< +1 when it runs the way the parameter grows, -1 the other way.
            float length; ///< How far it runs, perimeter fraction.
        } GlowCoverPieceSpan;

        /// neon-glow-cover.frag's pieceStart, verbatim: the span of a piece
        /// that starts at @p cwStart and runs @p length in direction
        /// @p cwSigma when the perimeter is walked clockwise. Under
        /// Winding::COUNTER_CLOCKWISE the parameter runs the other way, so the
        /// start is mirrored to <tt>1 - arcLen - cwStart</tt>, wrapped into
        /// [0, 1) (@p arcLen being a quarter arc's length, as the bake has
        /// it), and the direction flipped.
        inline GlowCoverPieceSpan GetGlowCoverPieceStart(float cwStart, float cwSigma, float arcLen, float length,
                                                         Winding winding)
        {
            if (winding == Winding::CLOCKWISE)
            {
                return GlowCoverPieceSpan{cwStart, cwSigma, length};
            }
            const float s = 1.0f - arcLen - cwStart;
            return GlowCoverPieceSpan{s - std::floor(s), -cwSigma, length};
        }

        /// Every piece's span, from the same lengths RenderGlowCoverPass hands
        /// the bake and through the same placement - straightStart and
        /// cornerStart in neon-glow-cover.frag, mirrored here. The table's
        /// dirty pieces are only exact while the two agree: change where the
        /// bake places a piece and this has to follow.
        inline std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> GetGlowCoverPieceSpans(const InstanceConfig &config)
        {
            const float perimeter = std::max(GetPerimeter(config), 1e-3f);
            const float radius = GetDrawnCornerRadius(config);
            const float ws = std::max(config.geometry.width - 2.0f * radius, 0.0f) / perimeter;
            const float hs = std::max(config.geometry.height - 2.0f * radius, 0.0f) / perimeter;
            const float arcLen = glm::half_pi<float>() * (radius / perimeter);
            const Winding w = config.geometry.winding;
            std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> spans;
            // Bands 0 and 1 hold the vertical straights (length hs), 2 and 3
            // the horizontal ones (ws); band b's corner has signs
            // ((b == 1 || b == 3) ? +1 : -1, (b >= 2) ? +1 : -1).
            spans[0] = GetGlowCoverPieceStart(2.0f * ws + 3.0f * arcLen + hs, 1.0f, arcLen, hs, w);
            spans[2] = GetGlowCoverPieceStart(ws + arcLen + hs, -1.0f, arcLen, hs, w);
            spans[4] = GetGlowCoverPieceStart(2.0f * ws + 2.0f * arcLen + hs, -1.0f, arcLen, ws, w);
            spans[6] = GetGlowCoverPieceStart(0.0f, 1.0f, arcLen, ws, w);
            for (int band = 0; band < 4; ++band)
            {
                const float sx = (band == 1 || band == 3) ? 1.0f : -1.0f;
                const float sy = (band >= 2) ? 1.0f : -1.0f;
                const float cw = (sx > 0.0f) ? ws + arcLen + ((sy > 0.0f) ? 0.0f : hs)
                                             : 2.0f * ws + 3.0f * arcLen + hs + ((sy > 0.0f) ? hs : 0.0f);
                spans[2 * band + 1] = GetGlowCoverPieceStart(cw, -sx * sy, arcLen, arcLen, w);
            }
            return spans;
        }

        /// Slack added to every span tested against a piece, in perimeter
        /// fractions: float round-off between this mirror and the bake, where
        /// a support that only touches a piece's end adds nothing either way.
        inline constexpr float GLOW_COVER_SPAN_SLACK = 1e-3f;

        /// The pieces whose perimeter span meets [@p lo, @p hi] (perimeter
        /// fractions, any wrap; hi - lo below 1), each widened by
        /// @ref GLOW_COVER_SPAN_SLACK.
        /// @return One bit per piece of @p spans, as mGlowCover's dirty masks number
        ///         them; every piece when the widened interval covers the ring.
        inline uint32_t GetGlowCoverPiecesTouching(const std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> &spans,
                                                   float lo, float hi)
        {
            lo -= GLOW_COVER_SPAN_SLACK;
            hi += GLOW_COVER_SPAN_SLACK;
            if (hi - lo >= 1.0f)
            {
                return GLOW_COVER_ALL_PIECES;
            }
            const float shift = std::floor(lo);
            lo -= shift;
            hi -= shift;
            uint32_t mask = 0;
            for (int i = 0; i < GLOW_COVER_PIECES; ++i)
            {
                const GlowCoverPieceSpan &p = spans[i];
                float p0 = (p.sign > 0.0f) ? p.start : p.start - p.length;
                p0 -= std::floor(p0);
                const float p1 = p0 + p.length;
                // Both in [0, 2); one lap either way covers every overlap.
                for (int lap = -1; lap <= 1; ++lap)
                {
                    if (lo + static_cast<float>(lap) <= p1 && p0 <= hi + static_cast<float>(lap))
                    {
                        mask |= 1u << i;
                        break;
                    }
                }
            }
            return mask;
        }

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

#endif // _NEON_GLOW_COVER_LAYOUT_H_
