#ifndef _DROPLETS_BAND_H_
#define _DROPLETS_BAND_H_

// The droplets' band geometry: the distances the shader writes, and the four
// strips (or one quad) that bound them. No GL, so a CPU test can hold it
// (tests/droplets-band-test.cpp).

#include "config/config.h"
#include "renderer/droplets/droplets-tuning.h"
#include "util/geometry-utils.h"
#include <algorithm>
#include <vector>

namespace EdgeLighting
{
    namespace DropletsBand
    {
        /// The signed-distance interval, in px from the rect edge, that
        /// droplets.frag can write into: it discards everything else.
        typedef struct BandExtent
        {
            float inner; ///< Nearest distance written (negative = inside the rect).
            float outer; ///< Furthest distance written.

            bool operator==(const BandExtent &o) const { return inner == o.inner && outer == o.outer; }
            bool operator!=(const BandExtent &o) const { return !(*this == o); }
        } BandExtent;

        /// @ref BandExtent for the followed shape's glow side. Inverts the shader's
        /// @c BandAcross over the window it keeps, @c across in [-GUARD, 1 + GUARD]
        /// (@ref DROPLET_BAND_GUARD):
        ///
        ///   INSIDE   across = (-sd - offset) / bw
        ///   OUTSIDE  across = ( sd - offset) / bw
        ///   BOTH     across = ( sd + bw / 2 - offset) / bw
        ///
        /// Both bounds clip: too tight an @c outer or @c inner cuts droplets off.
        /// The branches mirror the shader's, where anything not INSIDE or OUTSIDE is
        /// BOTH.
        inline BandExtent GetBandExtent(const Config &config)
        {
            const Shape &shape = config.ResolveShape(config.droplets.followShape);
            // Floored at 1 px as the shader floors it (`max(uBandWidth, 1.0)`), or the
            // two disagree about where `across` is 1.
            const float bw = std::max(config.droplets.bandWidth, 1.0f);
            const float offset = config.droplets.bandOffset;
            const float guard = static_cast<float>(DROPLET_BAND_GUARD);
            const float lo = -guard;       ///< Lowest `across` the shader keeps.
            const float hi = 1.0f + guard; ///< Highest.

            if (shape.glowSide == GlowSide::INSIDE)
            {
                // Negating flips the ends, so hi gives the inner bound here.
                return {-(offset + hi * bw), -(offset + lo * bw)};
            }
            if (shape.glowSide == GlowSide::OUTSIDE)
            {
                return {offset + lo * bw, offset + hi * bw};
            }
            return {offset + (lo - 0.5f) * bw, offset + (hi - 0.5f) * bw};
        }

        /// How far in from a rounded rect's box its largest inscribed axis-aligned box
        /// sits, per px of corner radius: 1 - 1 / sqrt(2). The strips are axis-aligned,
        /// so this box, not the rounded hole, is what they may leave uncovered.
        constexpr float CORNER_INSET = 0.292893219f;

        /// Slack, in px, on every boundary, for pixel-centre rounding: the shader's
        /// bound is a hard discard.
        constexpr float SAFETY_PX = 1.0f;

        /// The band's geometry in rect-local px about the origin, as triangles of
        /// (x, y) pairs: 24 vertices for a ring of four strips round a hole, 6 for the
        /// one quad it becomes when the band reaches the middle.
        ///
        /// The strips must tile, sharing exact edge coordinates: the pass blends
        /// premultiplied, so a pixel two strips cover composites twice and shows as a
        /// bright seam.
        inline std::vector<float> BuildBandStrips(const Config &config)
        {
            const BandExtent band = GetBandExtent(config);

            const RectGeometry &geometry = config.ResolveShape(config.droplets.followShape).geometry;
            const float halfW = geometry.width * 0.5f;
            const float halfH = geometry.height * 0.5f;

            // Outer bound: the box containing the rounded rect offset outward by the
            // furthest distance written. Floored at zero: a band far enough inside
            // erodes the rect away, and a zero-size ring draws nothing.
            const float ox = std::max(halfW + band.outer + SAFETY_PX, 0.0f);
            const float oy = std::max(halfH + band.outer + SAFETY_PX, 0.0f);

            // Inner bound, the hole: the box inscribed in the rounded rect offset by
            // band.inner, whose radius moves with it. The radius is the effective one
            // the shader is handed.
            const float radius = GeometryUtils::GetEffectiveCornerRadius(geometry);
            const float holeR = std::max(radius + band.inner, 0.0f);
            const float ix = halfW + band.inner - holeR * CORNER_INSET - SAFETY_PX;
            const float iy = halfH + band.inner - holeR * CORNER_INSET - SAFETY_PX;

            if (ix <= 0.0f || iy <= 0.0f)
            {
                // The band reaches the middle: no hole to cut.
                // clang-format off
                return {
                    -ox,  oy,  -ox, -oy,   ox, -oy,
                    -ox,  oy,   ox, -oy,   ox,  oy,
                };
                // clang-format on
            }

            // Four strips tiling the outer box minus the hole: top and bottom
            // run the full width, left and right fill the remaining height
            // between them.
            // clang-format off
            return {
                // top strip: full width, above the hole
                -ox,  oy,  -ox,  iy,   ox,  iy,
                -ox,  oy,   ox,  iy,   ox,  oy,
                // bottom strip: full width, below the hole
                -ox, -iy,  -ox, -oy,   ox, -oy,
                -ox, -iy,   ox, -oy,   ox, -iy,
                // left strip: between the two, left of the hole
                -ox,  iy,  -ox, -iy,  -ix, -iy,
                -ox,  iy,  -ix, -iy,  -ix,  iy,
                // right strip: between the two, right of the hole
                 ix,  iy,   ix, -iy,   ox, -iy,
                 ix,  iy,   ox, -iy,   ox,  iy,
            };
            // clang-format on
        }
    }
}

#endif // _DROPLETS_BAND_H_
