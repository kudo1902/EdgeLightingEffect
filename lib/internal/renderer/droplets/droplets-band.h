#ifndef _DROPLETS_BAND_H_
#define _DROPLETS_BAND_H_

// The droplets' band geometry, lifted out of droplets-renderer.cpp: the
// signed-distance extent the shader writes and the ring of four strips (or
// the one quad) that bounds it. No GL calls, so the strips can be tested
// without a context (tests/droplets-band-test.cpp).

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
        /// @c droplets.frag can write into. Its early bail discards everything
        /// else, so this is exactly what the geometry has to cover - and
        /// exactly what it may leave out.
        typedef struct BandExtent
        {
            float inner; ///< Nearest distance written (negative = inside the rect).
            float outer; ///< Furthest distance written.

            bool operator==(const BandExtent &o) const { return inner == o.inner && outer == o.outer; }
            bool operator!=(const BandExtent &o) const { return !(*this == o); }
        } BandExtent;

        /// @ref BandExtent for the live glow side.
        ///
        /// This inverts the shader's @c BandAcross for sd over the window it
        /// keeps, @c across in [-GUARD, 1 + GUARD] (@ref DROPLET_BAND_GUARD,
        /// shared with it verbatim through droplets-tuning.h):
        ///
        ///   INSIDE   across = (-sd - offset) / bw
        ///   OUTSIDE  across = ( sd - offset) / bw
        ///   BOTH     across = ( sd + bw / 2 - offset) / bw
        ///
        /// The if / if / fallthrough shape is the shader's own, deliberately:
        /// "anything that is not INSIDE or OUTSIDE is BOTH" then holds on both
        /// sides, so no glow side can ever reach a different branch here than
        /// it does there. A switch with a default would let the two disagree.
        ///
        /// The quad this used to build only needed @c outer - it was centred
        /// on the rect and grown, so its interior was covered whatever the
        /// side. The ring cuts a hole, so @c inner has to be right too, and
        /// being loose about it costs coverage rather than just fill.
        inline BandExtent GetBandExtent(const Config &config)
        {
            const Shape &shape = config.ResolveShape(config.droplets.followShape);
            // The shader floors the band at 1 px (`max(uBandWidth, 1.0)`) and
            // then divides by it, so the CPU has to floor it identically or
            // the two disagree about where `across` 1.0 sits.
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

        /// How far in from the straight-edged box of a rounded rect with radius
        /// r the largest INSCRIBED axis-aligned box sits: r * (1 - 1/sqrt(2)).
        ///
        /// The inscribed box touches the 45-degree point of each corner arc.
        /// The ring's hole is a rounded rect, but the strips that surround it
        /// are axis-aligned, so the hole they may leave uncovered is this box
        /// and not the rounded shape itself - the difference is four corner
        /// slivers, which the strips cover rather than omit.
        constexpr float CORNER_INSET = 0.292893219f;

        /// Rasterisation slack, in px, on every boundary the geometry derives.
        /// The shader's bound is a hard discard, not a fade, so this only has
        /// to absorb pixel-centre rounding.
        constexpr float SAFETY_PX = 1.0f;

        /// The band's draw geometry in rect-local px centred on the origin,
        /// as triangles of (x, y) pairs: 24 vertices (48 floats) for a ring of
        /// four strips around a hole, 6 (12 floats) for the one quad the ring
        /// degenerates to when the band reaches the middle.
        ///
        /// The strips must TILE, not merely cover. The pass blends
        /// premultiplied, so a pixel covered by two strips would be
        /// composited twice and come out brighter - a visible seam, not just
        /// wasted fill. Sharing exact edge coordinates is what prevents that:
        /// GL's fill rule hands a pixel on a shared edge to exactly one of the
        /// two triangles. Perturb one of these values without the other and
        /// the guarantee is gone in both directions - a bright seam, or a
        /// missing pixel line.
        inline std::vector<float> BuildBandStrips(const Config &config)
        {
            const BandExtent band = GetBandExtent(config);

            const RectGeometry &geometry = config.ResolveShape(config.droplets.followShape).geometry;
            const float halfW = geometry.width * 0.5f;
            const float halfH = geometry.height * 0.5f;

            // Outer bound. Offsetting the rounded rect outward by the furthest
            // distance written gives a shape contained in the axis-aligned box
            // of these half-extents, whatever the corner radius. Floored at
            // zero: a band that sits far enough inside erodes the rect away
            // entirely, and a zero-size ring correctly draws nothing.
            const float ox = std::max(halfW + band.outer + SAFETY_PX, 0.0f);
            const float oy = std::max(halfH + band.outer + SAFETY_PX, 0.0f);

            // Inner bound - the hole. Offsetting the rounded rect by
            // band.inner gives a rounded rect of these half-extents and this
            // radius; the ring may only omit what fits strictly inside it.
            //
            // The effective radius is the one the shader is handed, so the two
            // agree on the shape being offset. It never exceeds
            // min(halfW, halfH), and the offset moves radius and half-extents
            // together, so holeR cannot outgrow the box it rounds.
            const float radius = GeometryUtils::GetEffectiveCornerRadius(geometry);
            const float holeR = std::max(radius + band.inner, 0.0f);
            const float ix = halfW + band.inner - holeR * CORNER_INSET - SAFETY_PX;
            const float iy = halfH + band.inner - holeR * CORNER_INSET - SAFETY_PX;

            if (ix <= 0.0f || iy <= 0.0f)
            {
                // The band reaches the middle - a BOTH or INSIDE band as wide
                // as the rect, or a deep negative offset - so there is no hole
                // to cut. One quad, which is what the ring degenerates to.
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
