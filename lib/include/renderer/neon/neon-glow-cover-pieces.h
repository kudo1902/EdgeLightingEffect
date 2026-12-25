#ifndef _NEON_GLOW_COVER_PIECES_H_
#define _NEON_GLOW_COVER_PIECES_H_

// The table's eight pieces (four straights, four corner arcs) and where each
// lies on the perimeter, mirroring where the bake places them
// (straightStart / cornerStart in neon-glow-cover.frag): move a piece there and
// GetGlowCoverPieceSpans has to follow.

#include "renderer/neon/neon-geometry.h"
#include <array>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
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
    }
}

#endif // _NEON_GLOW_COVER_PIECES_H_
