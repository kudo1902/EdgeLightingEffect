#ifndef _NEON_GEOMETRY_ANNULUS_H_
#define _NEON_GEOMETRY_ANNULUS_H_

// The rect-centred annuli the neon draws (the glow quad, the edge ring, the
// blit): the boxes they are built from, the vertex emitter both partition
// halves share (PushAnnulus), the lit and ring extents, coverage tests between
// two annuli, and the ring field's packed layout.

#include "renderer/neon/neon-geometry-reach.h"
#include "renderer/neon/neon-geometry-regions.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        /// 1 - 1/sqrt(2): how far a rounded box's corner arc pulls the largest
        /// axis-aligned rectangle inside it in from the box's half-extents, per
        /// px of corner radius. That rectangle touches the arc at 45 degrees.
        inline constexpr float CORNER_INSET_FACTOR = 0.2928932f;

        /// Half-extents of the axis-aligned box that CONTAINS every point
        /// within signed distance @p dist of a rounded box with half-extents
        /// (@p hw, @p hh): the box itself grown by @p dist (shrunk for a
        /// negative one). Clamped at 0.
        inline glm::vec2 GetCircumscribedBox(float hw, float hh, float dist)
        {
            return glm::max(glm::vec2(hw + dist, hh + dist), glm::vec2(0.0f));
        }

        /// Half-extents of an axis-aligned box CONTAINED in the set of points
        /// within signed distance @p dist of a rounded box (@p hw, @p hh,
        /// corner radius @p r): that set is a rounded box grown by @p dist with
        /// its radius grown to match, and its largest inscribed rectangle clears
        /// the corner arc by CORNER_INSET_FACTOR of that radius. The hole
        /// construction SetupFillGeometry and the glow quad have always used,
        /// for either sign of @p dist. Clamped at 0.
        inline glm::vec2 GetInscribedBox(float hw, float hh, float r, float dist)
        {
            const float inset = std::max(r + dist, 0.0f) * CORNER_INSET_FACTOR;
            return glm::max(glm::vec2(hw + dist - inset, hh + dist - inset), glm::vec2(0.0f));
        }

        /// Append the two triangles of the rectangle [l, r] x [b, t], wound
        /// counter-clockwise like every other strip in this renderer.
        inline void PushRect(std::vector<float> &v, float l, float b, float r, float t)
        {
            const float quad[] = {l, t, l, b, r, b, l, t, r, b, r, t};
            v.insert(v.end(), std::begin(quad), std::end(quad));
        }

        /// Append the region inside the centred box @p outer and outside the
        /// centred box @p inner (both half-extents) as up to four rectangles
        /// that tile it without overlapping: top and bottom full width, left
        /// and right across the inner box's height only. @p inner is clipped
        /// to @p outer first, so this is the exact set difference whatever the
        /// two are - nothing for an empty @p outer, all of it for an empty
        /// @p inner.
        ///
        /// Every edge comes straight from the two boxes' own floats, so two
        /// calls that share a box share its edges bit for bit. That is what
        /// lets NeonInputs::SetupRingGeometry split the screen between the
        /// ring and the blit with no pixel drawn by both and none by neither.
        inline void PushAnnulus(std::vector<float> &v, glm::vec2 outer, glm::vec2 inner)
        {
            if (outer.x <= 0.0f || outer.y <= 0.0f)
            {
                return;
            }
            const float ix = std::min(inner.x, outer.x);
            const float iy = std::min(inner.y, outer.y);
            if (ix <= 0.0f || iy <= 0.0f)
            {
                PushRect(v, -outer.x, -outer.y, outer.x, outer.y);
                return;
            }
            if (iy < outer.y)
            {
                PushRect(v, -outer.x, iy, outer.x, outer.y);   // top: full width
                PushRect(v, -outer.x, -outer.y, outer.x, -iy); // bottom: full width
            }
            if (ix < outer.x)
            {
                PushRect(v, -outer.x, -iy, -ix, iy); // left: across the inner box only
                PushRect(v, ix, -iy, outer.x, iy);   // right
            }
        }

        /// How far either side of the rect edge the glow can still be non-zero
        /// once the one-sided cut and the cutoffs have been applied, in
        /// full-res px: @c in toward the centre, @c out away from it.
        typedef struct EdgeExtent
        {
            float in;  ///< Inward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
            float out; ///< Outward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
        } EdgeExtent;

        /// Slack, in full-res px, on @ref GetLitExtent "GetLitExtent": the half
        /// pixel the one-sided cut reaches back across the line (up to 0.71 px on a
        /// diagonal, where fwidth is 1.41), the ~0.2 px a diagonal moves a cutoff
        /// ramp's end past what CUTOFF_FLOOR_PX predicts, and rounding.
        inline constexpr float LIT_EDGE_SAFETY = 2.0f;

        /// The glow's lit band, @ref EdgeExtent. Mirrors exactly what the
        /// masks in neon.frag and neon-blit.frag take to an EXACT zero: past
        /// the cut, `back` (half a destination pixel) on the side glowSide
        /// culls; past a cutoff, the end of its fade (@ref GetCutoffEnd). A
        /// cutoff on the side glowSide culls is neutralised exactly as those
        /// shaders neutralise it. So beyond this extent, plus LIT_EDGE_SAFETY,
        /// every pass that composites the glow writes 0 - and drawing there is
        /// pure cost, which is what @ref NeonInputs::SetupRingGeometry stops
        /// paying for.
        inline EdgeExtent GetLitExtent(const InstanceConfig &config)
        {
            const InstanceNeon &neon = config.neon;
            EdgeExtent lit{CUTOFF_DISABLED_SIZE, CUTOFF_DISABLED_SIZE};
            if (neon.glowSide == GlowSide::OUTSIDE)
            {
                lit.in = 0.0f;
            }
            else if (neon.insideCutoff.enable)
            {
                lit.in = GetCutoffEnd(neon.insideCutoff, CUTOFF_FLOOR_PX);
            }
            if (neon.glowSide == GlowSide::INSIDE)
            {
                lit.out = 0.0f;
            }
            else if (neon.outsideCutoff.enable)
            {
                lit.out = GetCutoffEnd(neon.outsideCutoff, CUTOFF_FLOOR_PX);
            }
            return lit;
        }

        /// The edge ring's extent either side of the rect edge, in full-res px:
        /// @ref GetRingWidth, clipped to the lit band (@ref GetLitExtent plus
        /// LIT_EDGE_SAFETY). Past the lit band the ring would only shade
        /// pixels its own masks then take to zero - and the blit, which gets
        /// them instead, takes them to zero too - so the clip changes no
        /// pixel. What it changes is the bill: a one-sided glow drops the half
        /// of the ring on its dark side, and a cutoff band narrower than the
        /// ring drops what lies past the band.
        inline EdgeExtent GetRingExtent(const InstanceConfig &config, float scale)
        {
            const float ringWidth = GetRingWidth(config, scale);
            const EdgeExtent lit = GetLitExtent(config);
            return {std::min(ringWidth, lit.in + LIT_EDGE_SAFETY), std::min(ringWidth, lit.out + LIT_EDGE_SAFETY)};
        }

        /// The area @p a covers, full-res px^2: the box less the hole. Unclipped
        /// - the part off screen counts too. A hole of 0 on an axis subtracts
        /// nothing, so a box with no hole is the whole box.
        inline float GetAnnulusArea(const Annulus &a)
        {
            return 4.0f * (a.outer.x * a.outer.y - a.hole.x * a.hole.y);
        }

        /// Whether @p outer covers @p inner, each drawn as PushAnnulus draws
        /// it: a hole empty on either axis draws the whole box.
        inline bool AnnulusCovers(const Annulus &outer, const Annulus &inner)
        {
            const bool solid = outer.hole.x <= 0.0f || outer.hole.y <= 0.0f;
            const bool innerSolid = inner.hole.x <= 0.0f || inner.hole.y <= 0.0f;
            return glm::all(glm::lessThanEqual(inner.outer, outer.outer)) &&
                   (solid || (!innerSolid && glm::all(glm::greaterThanEqual(inner.hole, outer.hole))));
        }

        /// The packing (RingFieldLayout) for the ring @p ring centred at
        /// @p centerFull in a viewport of @p viewportWidth x @p viewportHeight.
        /// The hole is CONSERVATIVE - only pixels whose centre lies more than a
        /// pixel inside it - so every pixel the ring can draw falls in a strip.
        inline RingFieldLayout ComputeRingFieldLayout(const Annulus &ring, const glm::vec2 &centerFull,
                                                      int viewportWidth, int viewportHeight)
        {
            RingFieldLayout layout;
            // The box, in viewport px: every pixel whose centre the ring's outer
            // box can reach, with a pixel of slack each side, clipped to the
            // viewport - the ring is never rasterised past it.
            const glm::ivec2 lo = glm::max(glm::ivec2(ClampToIntRange(glm::floor(centerFull - ring.outer))) - 1, glm::ivec2(0));
            const glm::ivec2 hi =
                glm::min(glm::ivec2(ClampToIntRange(glm::ceil(centerFull + ring.outer))) + 1, glm::ivec2(viewportWidth, viewportHeight));
            layout.size = glm::max(hi - lo, glm::ivec2(0));
            layout.origin = glm::vec2(lo) - centerFull;

            // The hole, in box px: the pixels whose centre (lo + q + 0.5) lies
            // more than a pixel inside the ring's hole, which the ring therefore
            // never draws. With none, the bottom strip is the whole box.
            glm::ivec2 h0(0, layout.size.y);
            glm::ivec2 h1(0, layout.size.y);
            if (ring.hole.x > 1.0f && ring.hole.y > 1.0f)
            {
                const glm::ivec2 a =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::ceil(centerFull - ring.hole + 0.5f))) - lo, glm::ivec2(0), layout.size);
                const glm::ivec2 b =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::floor(centerFull + ring.hole - 1.5f))) + 1 - lo, glm::ivec2(0), layout.size);
                if (b.x > a.x && b.y > a.y)
                {
                    h0 = a;
                    h1 = b;
                }
            }
            layout.hole = glm::ivec4(h0, h1);

            // Bottom rows, then the top's, then the two side strips' - each as
            // many rows as it is wide, and as long as the hole is tall.
            const int bottom = h0.y;
            const int top = layout.size.y - h1.y;
            const int mid = h1.y - h0.y;
            const int left = (mid > 0) ? h0.x : 0;
            const int right = (mid > 0) ? layout.size.x - h1.x : 0;
            layout.rows = glm::ivec2(bottom + top, bottom + top + left);
            layout.atlas = glm::ivec2(std::max(layout.size.x, mid), bottom + top + left + right);
            return layout;
        }
    }
}

#endif // _NEON_GEOMETRY_ANNULUS_H_
