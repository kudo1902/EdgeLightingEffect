#ifndef _NEON_GLOW_COVER_TABLE_H_
#define _NEON_GLOW_COVER_TABLE_H_

// The glow coverage table's layout: the columns each band gives its straight
// and its corner, the overhangs, the main table's width from the rect and the
// halo width, the segment table's width from the narrowest bell, and the split
// between a band's two pieces that the bake and every read share
// (docs/design/neon-glow-cover-resolution-plan.md).

#include "renderer/neon/neon-geometry.h"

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

        /// The main table's layout at @p width columns, clamped to
        /// [GLOW_COVER_MIN_WIDTH, GLOW_COVER_MAX_WIDTH].
        inline GlowCoverLayout MakeGlowCoverLayout(int width)
        {
            GlowCoverLayout layout;
            layout.width = std::clamp(width, int(GLOW_COVER_MIN_WIDTH), int(GLOW_COVER_MAX_WIDTH));
            layout.overhang = GLOW_COVER_OVERHANG;
            layout.cornerOverhang = GLOW_COVER_CORNER_OVERHANG;
            layout.minInterior = GLOW_COVER_MIN_INTERIOR;
            return layout;
        }

        /// The columns the main table wants for @p config: the longest band at one
        /// column per S full-res px, S set by the halo width, plus the overhangs, in
        /// whole WIDTH_STEPs. See GLOW_COVER_PX_PER_COLUMN_PER_KH in neon-tuning.h.
        ///
        /// A function of the shape and the glow radius only, which re-bake every piece
        /// anyway, so a new width costs only its reallocation.
        inline int GetGlowCoverWidth(const InstanceConfig &config)
        {
            const float r = GetDrawnCornerRadius(config);
            const float straight = std::max(std::max(config.geometry.width, config.geometry.height) - 2.0f * r, 0.0f);
            const float longest = straight + glm::half_pi<float>() * r;
            const float kh = std::max(config.neon.glowRadius, static_cast<float>(EMISSION_MIN_WIDTH));
            const float spacing = std::clamp(static_cast<float>(GLOW_COVER_PX_PER_COLUMN_PER_KH) * kh,
                                             static_cast<float>(GLOW_COVER_MIN_PX_PER_COLUMN),
                                             static_cast<float>(GLOW_COVER_MAX_PX_PER_COLUMN));
            // In float until the clamp, or a degenerate rect overflows an int.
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

        /// The segment table's layout at @p width columns, clamped to
        /// [GLOW_COVER_SEG_MIN_WIDTH, GLOW_COVER_MAX_WIDTH].
        inline GlowCoverLayout MakeGlowCoverSegmentLayout(int width)
        {
            GlowCoverLayout layout;
            layout.width = std::clamp(width, int(GLOW_COVER_SEG_MIN_WIDTH), int(GLOW_COVER_MAX_WIDTH));
            layout.overhang = GLOW_COVER_SEG_OVERHANG;
            layout.cornerOverhang = GLOW_COVER_SEG_CORNER_OVERHANG;
            layout.minInterior = GLOW_COVER_MIN_INTERIOR;
            return layout;
        }

        /// The columns the segment table wants for @p block: the longest band at
        /// GLOW_COVER_SEG_COLUMNS_PER_SIGMA columns per standard deviation of the
        /// narrowest lit bell, plus the overhangs, up to @p mainWidth. The bell is
        /// exp(-(d invSigma)^2), so its deviation is 1 / (sqrt(2) invSigma) of the
        /// perimeter.
        /// @return GLOW_COVER_SEG_MIN_WIDTH when no segment sets a width; one with
        ///         invSigma 0 lights the whole ring uniformly and does not.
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

        /// How many of each band's @p layout Shared() columns go to its straight, the
        /// rest to its corner: .x for the vertical straights' bands, .y for the
        /// horizontal ones'. In proportion to the two lengths, each keeping the
        /// layout's minInterior.
        ///
        /// Computed here once and stored with the table: the bake and the reads work in
        /// different units, and a split each rounded for itself could land a column
        /// apart.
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
    }
}

#endif // _NEON_GLOW_COVER_TABLE_H_
